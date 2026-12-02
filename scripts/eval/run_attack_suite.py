#!/usr/bin/env python3
"""
E-IDS evaluaciona suite — kvantitativno merenje (docs/test-plan.md §4).

Po tipu napada šalje poznat broj poruka i meri preko REST API-ja (docs/api.md):

  - Detection rate   po tipu (koliko % je klasifikovano sa očekivanim reason-om)
  - False positive rate  (validne poruke pogrešno odbačene)
  - False negative rate  (napadi prošli kao accept)
  - Latencija        od slanja do pojavljivanja u GET /api/events
  - Propusnost       flood test (isporučeno / poslato)
  - Poređenje slojeva zaštite (CRC-only vs +SEQ vs +HMAC)

Režimi (--via):
  serial  Arduino-senzor linije (ID=..;SEQ=..;TYPE=..;VALUE=..;CRC=..) na ulaz STM32
          -> meri slojeve CRC / SEQ / rate / ID  (STM32 -> ESP32 -> backend)
  uart    EVT=... linije direktno na ESP32 RX (IO32), FTDI
          -> meri sloj HMAC (auth/spoofed) i replay na gateway-u
  http    Event JSON direktno na POST /api/events
          -> meri nezavisnu drugu HMAC proveru u Go backendu

Primeri:
  python3 scripts/eval/run_attack_suite.py --via serial --port /dev/ttyUSB0 --count 5
  python3 scripts/eval/run_attack_suite.py --via uart  --port /dev/ttyUSB1 --key $K --count 5
  python3 scripts/eval/run_attack_suite.py --via http  --base http://localhost:8080 --key $K
  python3 scripts/eval/run_attack_suite.py --via all --port /dev/ttyUSB0 --key $K

Zavisnosti: requests (+ pyserial za serial/uart režime).
"""

import argparse
import hashlib
import hmac
import json
import os
import statistics
import sys
import time
from datetime import datetime, timezone

MAC_BYTES = 4

# ---------------------------------------------------------------------------
# pomoćne funkcije
# ---------------------------------------------------------------------------

def trunc_mac(key: str, signed: str) -> str:
    d = hmac.new(key.encode(), signed.encode(), hashlib.sha256).digest()
    return d[:MAC_BYTES].hex().upper()


def crc16_ccitt(data: bytes) -> str:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return format(crc, "04X")


def now_iso() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def floor_now() -> datetime:
    """received_at u api.md ima rezoluciju od 1s (RFC3339 bez frakcija),
    zato se i t0 seče na sekundu — inače bi istosekundni događaji bili
    pogrešno odbačeni kao "pre početka testa". Tačnost latencije: ~1s."""
    return datetime.now(timezone.utc).replace(microsecond=0)


def parse_iso(s: str) -> datetime:
    return datetime.strptime(s, "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=timezone.utc)


class Backend:
    """REST klijent za Go backend (docs/api.md)."""

    def __init__(self, base: str, key: str):
        import requests
        self.requests = requests
        self.base = base.rstrip("/")
        self.key = key

    def post_event(self, ev: dict) -> int:
        r = self.requests.post(f"{self.base}/api/events", json=ev, timeout=5)
        return r.status_code

    def stats(self) -> dict:
        return self.requests.get(f"{self.base}/api/stats", timeout=5).json()

    def events(self, limit: int = 1000) -> list:
        r = self.requests.get(f"{self.base}/api/events", params={"limit": limit}, timeout=5)
        r.raise_for_status()
        return r.json()["events"]

    def wait_for(self, predicate, t0: datetime, timeout: float = 12.0):
        """Kuljo događaje dok predicate(ev) ne vrati (ev, latency_s)."""
        deadline = time.time() + timeout
        seen = {}
        while time.time() < deadline:
            for ev in self.events():
                try:
                    if parse_iso(ev["received_at"]) < t0:
                        continue
                except (KeyError, ValueError):
                    continue
                key = ev.get("event_id")
                if key in seen:
                    continue
                got = predicate(ev)
                if got:
                    # latencija: od prvog t0-a do prijema
                    lat = (parse_iso(ev["received_at"]) - t0).total_seconds()
                    seen[key] = lat
                    return ev, max(lat, 0.0), seen
            time.sleep(0.2)
        return None, None, seen


class SerialPort:
    def __init__(self, port: str, baud: int):
        try:
            import serial
        except ImportError:
            sys.exit("nedostaje pyserial: pip install pyserial")
        self.ser = serial.Serial(port, baud, timeout=1, write_timeout=3)
        time.sleep(0.3)

    def send(self, line: str):
        self.ser.write((line + "\n").encode())
        self.ser.flush()

    def close(self):
        self.ser.close()


# ---------------------------------------------------------------------------
# generatori poruka
# ---------------------------------------------------------------------------

def sensor_line(body: str, mode: str, seq: int, dev_id: str) -> str:
    if mode == "malformed":
        return body                       # bez ;CRC= polja
    crc = crc16_ccitt(body.encode())
    if mode == "bad_crc":
        crc = format(int(crc, 16) ^ 0x00FF, "04X")
    return f"{body};CRC={crc}"


def make_body(seq: int, dev_id: str = "01", value: float = 25.0) -> str:
    return f"ID={dev_id};SEQ={seq};TYPE=DATA;VALUE={value:.1f}"


# ---------------------------------------------------------------------------
# faze testa
# ---------------------------------------------------------------------------

# očekivana klasifikacija po tipu: (kategorija, expected_status, expected_reason)
SERIAL_CASES = [
    ("valid",            "attack_free", "accept", None),
    ("bad_crc",          "attack",      "reject", "crc"),
    ("malformed",        "attack",      "reject", "malformed"),
    ("replay",           "attack",      "reject", "replay"),
    ("unknown_id",       "attack",      "reject", "unknown_id"),
    ("flood",            "attack",      "reject", "rate_limit"),
]

UART_CASES = [
    ("evt_valid",        "attack_free", "accept", None),
    ("evt_spoof",        "attack",      "reject", "auth"),
    ("evt_nomac",        "attack",      "reject", "auth"),
    ("evt_replay",       "attack",      "reject", "replay"),
]


def run_serial(backend: Backend, port: SerialPort, args) -> dict:
    results = {}
    seq = args.seq_start

    for name, cat, exp_status, exp_reason in SERIAL_CASES:
        count = args.count if name != "flood" else max(args.count * 10, 30)
        t0 = floor_now()
        t_start = time.time()
        latencies = []
        arrived = 0

        for i in range(count):
            if name == "replay":
                # ponovi TAJ isti body (isti SEQ) dva puta zaredom
                body = make_body(seq - 1 if i == 0 else seq - 1, args.id)
                # prvi red u paru je već poslat u fazi "valid"; ovde šaljemo repliku
                line = sensor_line(body, "ok", seq, args.id)
                port.send(line)
            elif name == "flood":
                body = make_body(seq, args.id)
                port.send(sensor_line(body, "ok", seq, args.id))
                seq += 1
            else:
                dev = "99" if name == "unknown_id" else args.id
                body = make_body(seq, dev)
                mode = {"bad_crc": "bad_crc", "malformed": "malformed"}.get(name, "ok")
                port.send(sensor_line(body, mode, seq, dev))
                if name not in ("bad_crc", "malformed"):
                    seq += 1
                else:
                    seq += 1
            time.sleep(args.interval if name != "flood" else 0.01)

        # svi poslati događaji treba da se pojave
        deadline = time.time() + 15
        seen_ids = set()
        while time.time() < deadline:
            for ev in backend.events():
                try:
                    if parse_iso(ev["received_at"]) < t0:
                        continue
                except (KeyError, ValueError):
                    continue
                seen_ids.add(ev["event_id"])
            if len(seen_ids) >= count:
                break
            time.sleep(0.3)

        events = [e for e in backend.events()
                  if e.get("received_at") and parse_iso(e["received_at"]) >= t0]
        expected_hit = sum(1 for e in events
                           if e["status"] == exp_status and e.get("reason") == exp_reason)
        accepted = sum(1 for e in events if e["status"] == "accept")

        results[name] = {
            "category": cat,
            "sent": count,
            "arrived": len(events),
            "expected": expected_hit,
            "detection_rate": round(expected_hit / count, 3) if count else 0.0,
            "false_positive_rate": (round((count - expected_hit) / count, 3)
                                    if cat == "attack_free" and count else 0.0),
            "false_negative_rate": (round(accepted / count, 3)
                                    if cat == "attack" and count else 0.0),
            "expected_status": exp_status,
            "expected_reason": exp_reason,
            "duration_s": round(time.time() - t_start, 2),
        }
        print(f"  [{name:12s}] poslano={count:3d} stiglo={len(events):3d} "
              f"očekivano={expected_hit:3d} "
              f"detection={results[name]['detection_rate']:.0%}")
    return results


def run_uart(backend: Backend, port: SerialPort, args) -> dict:
    if not args.key:
        sys.exit("--key je obavezan za --via uart")
    results = {}
    seq = args.seq_start

    for name, cat, exp_status, exp_reason in UART_CASES:
        count = args.count
        t0 = floor_now()
        sent_lines = []

        for _ in range(count):
            signed = f"EVT=ACCEPT;MSG={make_body(seq, args.id, 9999.9 if name == 'evt_spoof' else 25.0)}"
            if name == "evt_valid":
                line = signed + ";MAC=" + trunc_mac(args.key, signed)
                seq += 1
            elif name == "evt_spoof":
                line = signed + ";MAC=00000000"
                seq += 1
            elif name == "evt_nomac":
                line = signed
                seq += 1
            else:  # evt_replay: validan MAC sa STARIM seq (novim za ovu fazu)
                signed = f"EVT=ACCEPT;MSG={make_body(args.seq_start, args.id, 25.0)}"
                line = signed + ";MAC=" + trunc_mac(args.key, signed)
            port.send(line)
            sent_lines.append(line)
            time.sleep(args.interval)

        deadline = time.time() + 15
        found = {}
        while time.time() < deadline:
            for ev in backend.events():
                if ev.get("received_at") and parse_iso(ev["received_at"]) >= t0:
                    found[ev.get("event_id")] = ev
            if len(found) >= count:
                break
            time.sleep(0.3)

        events = list(found.values())
        expected_hit = sum(1 for e in events
                           if e["status"] == exp_status and e.get("reason") == exp_reason)
        accepted = sum(1 for e in events if e["status"] == "accept")
        spoofed = sum(1 for e in events if e.get("reason") == "auth")

        results[name] = {
            "category": cat,
            "sent": count,
            "arrived": len(events),
            "expected": expected_hit,
            "detection_rate": round(expected_hit / count, 3) if count else 0.0,
            "false_positive_rate": (round((count - expected_hit) / count, 3)
                                    if cat == "attack_free" and count else 0.0),
            "false_negative_rate": (round(accepted / count, 3)
                                    if cat == "attack" and count else 0.0),
            "spoofed_counter": spoofed,
            "expected_status": exp_status,
            "expected_reason": exp_reason,
        }
        print(f"  [{name:12s}] poslato={count:3d} stiglo={len(events):3d} "
              f"očekivano={expected_hit:3d} detection={results[name]['detection_rate']:.0%} "
              f"spoofed={spoofed}")
    return results


def run_http(backend: Backend, args) -> dict:
    if not args.key:
        sys.exit("--key je obavezan za --via http")
    results = {}
    seq = args.seq_start

    cases = [
        ("http_valid",       "attack_free", "accept", None,      True),
        ("http_bad_mac",     "attack",      "reject", "auth",    True),
        ("http_nomac",       "attack",      "reject", "auth",    False),
        ("http_stolen_mac",  "attack",      "reject", "auth",    True),
    ]

    for name, cat, exp_status, exp_reason, claimed_valid in cases:
        count = args.count
        t0 = floor_now()
        status_codes = []
        latencies = []

        for i in range(count):
            s = f"EVT=ACCEPT;MSG={make_body(seq, args.id)}"
            if name == "http_valid":
                raw = s + ";MAC=" + trunc_mac(args.key, s)
                claimed = True
            elif name == "http_bad_mac":
                raw = s + ";MAC=DEADBEEF"
                claimed = True
            elif name == "http_nomac":
                raw = s
                claimed = True
            else:  # http_stolen_mac: MAC od druge (validne) linije na ovoj liniji
                other = f"EVT=ACCEPT;MSG={make_body(1, args.id)}"
                raw = s + ";MAC=" + trunc_mac(args.key, other)
                claimed = True
            seq += 1

            ev = {
                "schema_version": 1,
                "event_id": f"evt_suite_{name}_{i}",
                "device_uptime_ms": int(time.time() * 1000) % 1000000,
                "source": "stm32",
                "status": "accept",
                "reason": None,
                "mac_valid": claimed,
                "message": {"id": args.id, "seq": seq - 1, "type": "DATA", "value": 25.0},
                "raw_line": raw,
            }
            t_send = time.time()
            code = backend.post_event(ev)
            status_codes.append(code)
            latencies.append(round(time.time() - t_send, 4))
            time.sleep(args.interval)

        time.sleep(1.0)
        events = [e for e in backend.events()
                  if e.get("received_at") and parse_iso(e["received_at"]) >= t0]
        expected_hit = sum(1 for e in events
                           if e["status"] == exp_status and e.get("reason") == exp_reason)
        accepted = sum(1 for e in events if e["status"] == "accept")

        results[name] = {
            "category": cat,
            "sent": count,
            "arrived": len(events),
            "expected": expected_hit,
            "http_2xx": sum(1 for c in status_codes if 200 <= c < 300),
            "detection_rate": round(expected_hit / count, 3) if count else 0.0,
            "false_positive_rate": (round((count - expected_hit) / count, 3)
                                    if cat == "attack_free" and count else 0.0),
            "false_negative_rate": (round(accepted / count, 3)
                                    if cat == "attack" and count else 0.0),
            "avg_post_latency_s": round(statistics.mean(latencies), 4) if latencies else 0.0,
            "expected_status": exp_status,
            "expected_reason": exp_reason,
        }
        print(f"  [{name:16s}] poslato={count} stiglo={len(events)} "
              f"očekivano={expected_hit} detection={results[name]['detection_rate']:.0%}")
    return results


def run_throughput(backend: Backend, port: SerialPort, args) -> dict:
    """Flood: meri koliko poruka stiže i koliko je isporučeno u sekundi."""
    n = args.flood_count
    seq = args.seq_start + 10000
    t0 = floor_now()
    t_start = time.time()
    for i in range(n):
        body = make_body(seq + i, args.id, 20.0 + (i % 100) / 10.0)
        port.send(sensor_line(body, "ok", seq + i, args.id))
    t_send_end = time.time()
    time.sleep(3)

    events = [e for e in backend.events()
              if e.get("received_at") and parse_iso(e["received_at"]) >= t0]
    delivered = len(events)
    duration = max(t_send_end - t_start, 1e-6)
    return {
        "sent": n,
        "delivered": delivered,
        "delivery_rate": round(delivered / n, 3) if n else 0.0,
        "send_rate_msg_s": round(n / duration, 1),
        "accepted": sum(1 for e in events if e["status"] == "accept"),
        "rejected": sum(1 for e in events if e["status"] == "reject"),
        "rate_limit_rejects": sum(1 for e in events if e.get("reason") == "rate_limit"),
    }


# ---------------------------------------------------------------------------
# izveštaj
# ---------------------------------------------------------------------------

def summarize(all_results: dict) -> dict:
    detection = {}
    fp_total = fp_n = fn_total = fn_n = 0
    for phase, cases in all_results.items():
        if not isinstance(cases, dict):
            continue
        for name, r in cases.items():
            if not isinstance(r, dict) or "detection_rate" not in r:
                continue
            detection[f"{phase}/{name}"] = r["detection_rate"]
            if r["category"] == "attack_free":
                fp_total += r.get("false_positive_rate", 0)
                fp_n += 1
            else:
                fn_total += r.get("false_negative_rate", 0)
                fn_n += 1
    return {
        "detection_rate_by_case": detection,
        "avg_detection_rate": round(statistics.mean(detection.values()), 3)
                               if detection else 0.0,
        "false_positive_rate": round(fp_total / fp_n, 3) if fp_n else 0.0,
        "false_negative_rate": round(fn_total / fn_n, 3) if fn_n else 0.0,
        "layer_comparison": {
            "crc_only":      detection.get("serial/bad_crc"),
            "crc_plus_seq":  detection.get("serial/replay"),
            "crc_plus_rate": detection.get("serial/flood"),
            "crc_plus_id":   detection.get("serial/unknown_id"),
            "hmac_gateway":  detection.get("uart/evt_spoof"),
            "hmac_backend":  detection.get("http/http_bad_mac"),
        },
    }


def main() -> int:
    p = argparse.ArgumentParser(description="E-IDS attack evaluation suite")
    p.add_argument("--via", choices=["serial", "uart", "http", "all"], default="all")
    p.add_argument("--base", default=os.environ.get("EIDS_BASE", "http://localhost:8080"),
                   help="Go backend base URL")
    p.add_argument("--port", help="serijski port za serial/uart režim")
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--key", default=os.environ.get("EIDS_HMAC_KEY"),
                   help="HMAC ključ (ili EIDS_HMAC_KEY)")
    p.add_argument("--id", default="01")
    p.add_argument("--seq-start", type=int, default=1000)
    p.add_argument("--count", type=int, default=5, help="poruka po tipu napada")
    p.add_argument("--interval", type=float, default=0.25)
    p.add_argument("--flood-count", type=int, default=100)
    p.add_argument("--out", default="reports/attack_suite_report.json")
    args = p.parse_args()

    backend = Backend(args.base, args.key or "")
    try:
        backend.stats()
    except Exception as e:
        sys.exit(f"backend {args.base} nije dostupan: {e}")

    all_results = {"meta": {"started_at": now_iso(), "via": args.via, "base": args.base}}

    if args.via in ("serial", "all"):
        if not args.port:
            sys.exit("--port je obavezan za serial/uart režim")
        print(f"== serial (Arduino->STM32->ESP32->Go) na {args.port}@{args.baud} ==")
        port = SerialPort(args.port, args.baud)
        try:
            all_results["serial"] = run_serial(backend, port, args)
            all_results["throughput"] = run_throughput(backend, port, args)
            print(f"  [throughput  ] poslato={all_results['throughput']['sent']} "
                  f"isporučeno={all_results['throughput']['delivered']} "
                  f"({all_results['throughput']['delivery_rate']:.0%})")
        finally:
            port.close()

    if args.via in ("uart", "all"):
        port = SerialPort(args.port, args.baud)
        print(f"== uart (direktna injekcija na ESP32 RX) na {args.port} ==")
        try:
            all_results["uart"] = run_uart(backend, port, args)
        finally:
            port.close()

    if args.via in ("http", "all"):
        print(f"== http (Event JSON -> Go backend, druga HMAC provera) ==")
        all_results["http"] = run_http(backend, args)

    all_results["summary"] = summarize(all_results)
    all_results["meta"]["finished_at"] = now_iso()

    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump(all_results, f, indent=2, ensure_ascii=False)

    print()
    s = all_results["summary"]
    print("== SUMMARY ==")
    print(f"  prosječna detection rate : {s['avg_detection_rate']:.1%}")
    print(f"  false positive rate      : {s['false_positive_rate']:.1%}")
    print(f"  false negative rate      : {s['false_negative_rate']:.1%}")
    print("  poređenje slojeva:")
    for k, v in s["layer_comparison"].items():
        print(f"    {k:16s}: {'n/a' if v is None else f'{v:.0%}'}")
    print(f"  izveštaj: {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
