#!/usr/bin/env python3
"""
E-IDS referentna implementacija: CRC-16/CCITT + skraćeni HMAC-SHA256 MAC.

Ovo je "izvor istine" za sva tri firmware sloja (Arduino, STM32, ESP32) i za
Go backend. Ako se bilo koja strana ne poklapa sa ovim skriptom — ona je pogrešna.

CRC (docs/protocol.md §1):
    CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, bez refleksije, bez xorout-a,
    nad delom linije pre ";CRC=", prikazan kao 4 velika hex karaktera.

MAC (docs/protocol.md §3):
    MAC = HMAC-SHA256(kljuc, deo_linije_pre_"MAC=")[:4 bajta] -> 8 hex karaktera.
    Primer: EVT=ACCEPT;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.4;MAC=FE0D3208

Korišćenje:
    python3 tools/crc16_hmac_ref.py crc  "ID=01;SEQ=15;TYPE=DATA;VALUE=25.4"
    python3 tools/crc16_hmac_ref.py line --key SECRET "ID=01;SEQ=15;TYPE=DATA;VALUE=25.4"
    python3 tools/crc16_hmac_ref.py mac  --key SECRET "EVT=ACCEPT;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.4"
    python3 tools/crc16_hmac_ref.py verify --key SECRET "EVT=ACCEPT;MSG=...;MAC=FE0D3208"

Ključ se može dati i preko okruženja: EIDS_HMAC_KEY (iz backend/.env).
"""

import argparse
import binascii
import hashlib
import hmac
import os
import sys

CRC_INIT = 0xFFFF
CRC_POLY = 0x1021
MAC_BYTES = 4          # skraćen MAC: 4 bajta = 8 hex karaktera


def crc16_ccitt(data: bytes, init: int = CRC_INIT) -> int:
    """CRC-16/CCITT-FALSE (ista logika kao crc16() u Arduino i STM32 kodu)."""
    crc = init
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ CRC_POLY) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def crc16_hex(data: bytes) -> str:
    return format(crc16_ccitt(data), "04X")


def hmac_trunc_hex(key: bytes, msg: bytes, nbytes: int = MAC_BYTES) -> str:
    """HMAC-SHA256(key, msg)[:nbytes] kao veliki hex (8 karaktera za 4 bajta)."""
    digest = hmac.new(key, msg, hashlib.sha256).digest()
    return digest[:nbytes].hex().upper()


def split_signed_part(line: str) -> tuple[str, str | None]:
    """Vraća (deo_linije_pre_MAC, mac_hex_ili_None)."""
    idx = line.find(";MAC=")
    if idx < 0:
        if line.startswith("MAC="):
            return "", None
        return line, None
    return line[:idx], line[idx + 5:]


def cmd_crc(args) -> int:
    body = args.message.encode()
    print(crc16_hex(body))
    return 0


def cmd_mac(args) -> int:
    key = get_key(args)
    signed, _ = split_signed_part(args.message)
    print(hmac_trunc_hex(key, signed.encode()))
    return 0


def cmd_line(args) -> int:
    """Napravi kompletnu senzorsku liniju sa CRC-om (Arduino -> STM32)."""
    body = args.message
    print(f"{body};CRC={crc16_hex(body.encode())}")
    return 0


def cmd_event(args) -> int:
    """Napravi kompletnu event liniju sa MAC-om (STM32 -> ESP32)."""
    key = get_key(args)
    signed = args.message.rstrip("\n")
    mac = hmac_trunc_hex(key, signed.encode())
    print(f"{signed};MAC={mac}")
    return 0


def cmd_verify(args) -> int:
    """Proveri da li linija ima validan MAC (kao ESP32 i Go backend)."""
    key = get_key(args)
    signed, mac = split_signed_part(args.message.rstrip("\n"))
    if mac is None:
        print("FAIL: linija nema ;MAC= polje")
        return 2
    expected = hmac_trunc_hex(key, signed.encode())
    if len(mac) != 8:
        print(f"FAIL: MAC mora imati 8 hex karaktera (ima {len(mac)})")
        return 2
    if hmac.compare_digest(expected, mac.upper()):
        print("OK")
        return 0
    print(f"FAIL: očekivano {expected}, u liniji {mac.upper()}")
    return 1


def get_key(args) -> bytes:
    key = args.key or os.environ.get("EIDS_HMAC_KEY", "")
    if not key:
        sys.exit("greška: nema ključa — koristi --key ili EIDS_HMAC_KEY")
    return key.encode()


def main() -> int:
    p = argparse.ArgumentParser(description="E-IDS CRC16 + HMAC referenca")
    sub = p.add_subparsers(dest="cmd", required=True)

    sp = sub.add_parser("crc", help="CRC-16/CCITT nad porukom (bez ;CRC= dela)")
    sp.add_argument("message")
    sp.set_defaults(func=cmd_crc)

    sp = sub.add_parser("line", help="Celokupna Arduino linija sa CRC-om")
    sp.add_argument("message")
    sp.set_defaults(func=cmd_line)

    sp = sub.add_parser("mac", help="Skraćeni HMAC MAC za event liniju (bez ;MAC= polja)")
    sp.add_argument("message")
    sp.add_argument("--key", help="HMAC ključ (ili EIDS_HMAC_KEY)")
    sp.set_defaults(func=cmd_mac)

    sp = sub.add_parser("event", help="Event linija sa MAC-om (STM32 -> ESP32)")
    sp.add_argument("message", help="deo pre ;MAC=, npr. EVT=ACCEPT;MSG=ID=01;...")
    sp.add_argument("--key")
    sp.set_defaults(func=cmd_event)

    sp = sub.add_parser("verify", help="Provera MAC-a u kompletnoj liniji")
    sp.add_argument("message")
    sp.add_argument("--key")
    sp.set_defaults(func=cmd_verify)

    args = p.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
