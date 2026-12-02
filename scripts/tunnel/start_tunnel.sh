#!/usr/bin/env bash
# =============================================================================
# scripts/tunnel/start_tunnel.sh — javni tunel: ESP32 (10.10.23.x) → backend :8080
#
# Redosled u auto režimu:
#   1a  preduslov: backend mora da odgovara na http://localhost:8080/api/stats
#   1b  cloudflared quick tunnel (HTTPS)  — max 4 pokušaja pri 429 (30/60/120s)
#   1c  localhost.run preko SSH porta 22  (HTTPS, -R 80:localhost:8080)
#
# Skripta NE MENJA secrets.h (raniji sed u scripts/tunnel.sh je ispuštao
# navodnike) — ispisuje linije koje ti ručno upisuješ.
# Ostaje u prvom planu dok tunel radi; Ctrl+C gasi procese koje je sama
# pokrenula. Izuzetak: ako je zatekla VEĆ RADEĆI tunel (reuse zbog Cloudflare
# rate-limita), njega ne gasi — vidi ispis na kraju.
#
# Upotreba:
#   ./scripts/tunnel/start_tunnel.sh                        # auto
#   ./scripts/tunnel/start_tunnel.sh --provider cloudflared
#   ./scripts/tunnel/start_tunnel.sh --provider localhostrun
# =============================================================================
set -uo pipefail

PROVIDER=auto
while [ $# -gt 0 ]; do
  case "$1" in
    --provider)   PROVIDER="${2:-}"; shift 2 ;;
    --provider=*) PROVIDER="${1#*=}"; shift ;;
    -h|--help)    grep '^# ' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) err_msg="greška: nepoznat argument: $1 (koristi --provider cloudflared|localhostrun|auto)"
       printf '%s\n' "$err_msg" >&2; exit 2 ;;
  esac
done
case "$PROVIDER" in
  cloudflared|localhostrun|auto) ;;
  *) printf 'greška: --provider mora biti cloudflared|localhostrun|auto (dobijeno: %s)\n' "$PROVIDER" >&2
     exit 2 ;;
esac

CLOUD_LOG=/tmp/eids_cloudflared.log
SSH_LOG=/tmp/eids_localhostrun.log

URL=""           # uspešan tunnel URL (https://...)
TUNEL_PID=""     # PID tunela koji OVA skripta treba da ugasi na izlazu
TUNEL_REUSED=0   # 1 = zatekla ga, pa ga NE gasi (nije ga ona pokrenula)

log() { printf '%s\n' "$*"; }
err() { printf '%s\n' "$*" >&2; }

cleanup() {
  if [ "$TUNEL_REUSED" = "0" ] && [ -n "$TUNEL_PID" ]; then
    kill "$TUNEL_PID" 2>/dev/null || true
  fi
}
trap 'cleanup; exit 130' INT
trap 'cleanup' EXIT

# -----------------------------------------------------------------------------
# Test: curl $URL/api/stats mora vratiti JSON našeg backend-a.
# Kampus DNS je ranije bio neredovit za *.trycloudflare.com → ako plain curl
# ne uspe, ponovi preko DoH + --resolve (izmereno ranije, ne pretpostavka).
# -----------------------------------------------------------------------------
test_url() {
  local url="$1" host ip out rc
  host="${url#https://}"; host="${host%%/*}"

  if out="$(curl -fsS --max-time 10 "$url/api/stats" 2>&1)"; then
    if printf '%s' "$out" | grep -q '"schema_version"'; then
      log "test $url/api/stats → OK (plain curl)"
      return 0
    fi
    err "test NIJE vratio JSON backend-a: $out"
    return 1
  else
    rc=$?
    err "plain curl neuspeo (exit $rc): ${out:-prazno}"
  fi

  ip="$(curl -fsS --max-time 10 -H 'accept: application/dns-json' \
        "https://cloudflare-dns.com/dns-query?name=$host&type=A" 2>/dev/null \
        | grep -oE '"data":"[0-9.]+"' | head -1 | cut -d'"' -f4 || true)"
  if [ -z "$ip" ]; then
    err "DoH nije vratio A zapis za $host"
    return 1
  fi
  if out="$(curl -fsS --max-time 10 --resolve "$host:443:$ip" "$url/api/stats" 2>&1)" &&
     printf '%s' "$out" | grep -q '"schema_version"'; then
    log "test $url/api/stats → OK (DoH + --resolve, IP $ip)"
    return 0
  fi
  err "DoH test takođe neuspeo: ${out:-prazno}"
  return 1
}

# -----------------------------------------------------------------------------
# 1b — cloudflared quick tunnel (HTTPS)
# -----------------------------------------------------------------------------
try_cloudflared() {
  if ! command -v cloudflared >/dev/null 2>&1; then
    err "1b greška: cloudflared nije instaliran (pacman -S cloudflared)"
    return 1
  fi

  # Brzi put: već radi zdrav tunel? Svako NOVO kreiranje troši Cloudflare
  # rate-limit za quick tunnel-e (izmereno danas: 429 Tunnelstore request failed).
  local oldpid oldurl
  oldpid="$(pgrep -f 'cloudflared tunnel.*--url http://localhost:8080' | head -1 || true)"
  if [ -n "$oldpid" ]; then
    oldurl="$(grep -hoE 'https://[a-z0-9-]+\.trycloudflare\.com' \
                "$CLOUD_LOG" /tmp/opencode/eids-tunnel.log 2>/dev/null | head -1 || true)"
    if [ -n "$oldurl" ] && test_url "$oldurl"; then
      URL="$oldurl"; TUNEL_PID="$oldpid"; TUNEL_REUSED=1
      log "1b: koristim VEĆ RADEĆI tunel (PID $oldpid) → $URL"
      return 0
    fi
    log "1b: postojeći tunel (PID $oldpid) ne prolazi test — gasim ga i pravim novi"
    kill "$oldpid" 2>/dev/null || true
    sleep 1
  fi

  # Novo kreiranje: max 4 pokušaja; 429 → rastuće pauze 30/60/120s;
  # naizmenično podrazumevani protokol i --protocol http2.
  local attempt wait_s=0 i got pid
  local -a args
  for attempt in 1 2 3 4; do
    if [ "$wait_s" -gt 0 ]; then
      log "1b: čekam ${wait_s}s (Cloudflare 429 rate-limit)..."
      sleep "$wait_s"
    fi
    rm -f "$CLOUD_LOG"
    args=(tunnel --no-autoupdate --url http://localhost:8080)
    if [ $((attempt % 2)) -eq 0 ]; then
      args+=(--protocol http2)
      log "1b: cloudflared pokušaj $attempt/4 (--protocol http2)..."
    else
      log "1b: cloudflared pokušaj $attempt/4..."
    fi
    cloudflared "${args[@]}" >"$CLOUD_LOG" 2>&1 &
    pid=$!
    TUNEL_PID="$pid"; TUNEL_REUSED=0

    got=""
    for i in $(seq 1 30); do
      kill -0 "$pid" 2>/dev/null || break        # izašao pre nego što je dobio URL
      got="$(grep -hoE 'https://[a-z0-9-]+\.trycloudflare\.com' "$CLOUD_LOG" 2>/dev/null | head -1 || true)"
      [ -n "$got" ] && break
      sleep 1
    done

    if [ -n "$got" ]; then
      if test_url "$got"; then
        URL="$got"
        log "1b: tunnel URL → $URL"
        return 0
      fi
      err "1b: dobio sam URL ($got) ali test ne prolazi"
      kill "$pid" 2>/dev/null || true; TUNEL_PID=""
      wait_s=0
    else
      kill "$pid" 2>/dev/null || true; TUNEL_PID=""
      if grep -q "429" "$CLOUD_LOG" 2>/dev/null; then
        wait_s=$(( attempt == 1 ? 30 : (attempt == 2 ? 60 : 120) ))
        err "1b: Cloudflare 429 (Tunnelstore request failed) — sledeći pokušaj za ${wait_s}s"
      else
        wait_s=0
        err "1b: pokušaj $attempt neuspeo; poslednjih 5 linija $CLOUD_LOG:"
        tail -n 5 "$CLOUD_LOG" >&2 2>/dev/null || true
      fi
    fi
  done

  err "1b: cloudflared neuspeo posle 4 pokušaja (log: $CLOUD_LOG)"
  return 1
}

# -----------------------------------------------------------------------------
# 1c — localhost.run preko SSH porta 22 (HTTPS na javnoj strani)
# -----------------------------------------------------------------------------
try_localhostrun() {
  log "1c: provera izlaznog porta 22 do localhost.run..."
  if ! nc -zv -w 5 localhost.run 22; then
    err "1c: neuspeo izlaz na localhost.run:22 (tačna greška gore) — preskačem"
    return 1
  fi

  # zastareli ssh iz prethodnog (npr. silom prekinutog) pokretanja ove skripte
  pkill -f 'ssh .*nokey@localhost\.run' 2>/dev/null || true
  sleep 1

  rm -f "$SSH_LOG"
  log "1c: ssh -R 80:localhost:8080 nokey@localhost.run..."
  ssh -o StrictHostKeyChecking=accept-new -o ServerAliveInterval=30 \
      -R 80:localhost:8080 nokey@localhost.run >"$SSH_LOG" 2>&1 &
  local pid=$!
  TUNEL_PID="$pid"; TUNEL_REUSED=0

  local got="" i
  for i in $(seq 1 30); do
    kill -0 "$pid" 2>/dev/null && break           # ssh izašao (greška) — vidi log
    got="$(grep -hoE 'https://[a-z0-9-]+(\.[a-z0-9-]+)+' "$SSH_LOG" 2>/dev/null \
           | grep -vE 'localhost\.run|github\.com|example\.com' | head -1 || true)"
    got="${got%.}"
    [ -n "$got" ] && break
    sleep 1
  done
  # poslednja šansa: URL može stajati u logu i ako je ssh u međuvremenu izašao
  if [ -z "$got" ]; then
    got="$(grep -hoE 'https://[a-z0-9-]+(\.[a-z0-9-]+)+' "$SSH_LOG" 2>/dev/null \
           | grep -vE 'localhost\.run|github\.com|example\.com' | head -1 || true)"
    got="${got%.}"
  fi

  if [ -z "$got" ]; then
    err "1c: nisam izvukao URL iz $SSH_LOG; poslednjih 10 linija:"
    tail -n 10 "$SSH_LOG" >&2 2>/dev/null || true
    kill "$pid" 2>/dev/null || true; TUNEL_PID=""
    return 1
  fi
  if ! test_url "$got"; then
    err "1c: URL $got ne prolazi test; poslednjih 10 linija $SSH_LOG:"
    tail -n 10 "$SSH_LOG" >&2 2>/dev/null || true
    kill "$pid" 2>/dev/null || true; TUNEL_PID=""
    return 1
  fi
  URL="$got"
  log "1c: tunnel URL → $URL"
  return 0
}

# =============================================================================
# 1a — preduslov
# =============================================================================
log "1a: provera backend-a na http://localhost:8080/api/stats"
if ! RESP="$(curl -fsS --max-time 3 http://localhost:8080/api/stats 2>&1)"; then
  err "greška: backend ne odgovara: $RESP"
  err "pokreni ./scripts/dev.sh u drugom terminalu pa ponovi ovu skriptu."
  exit 1
fi
log "1a: backend OK → $RESP"

# =============================================================================
# 1b / 1c — po izboru (default auto)
# =============================================================================
case "$PROVIDER" in
  cloudflared)
    try_cloudflared || exit 1 ;;
  localhostrun)
    try_localhostrun || exit 1 ;;
  auto)
    if ! try_cloudflared; then
      log "1b neuspeo → prelazak na 1c (localhost.run)"
      if ! try_localhostrun; then
        err "=== OBA provajdera neuspešna — šta je probano ==="
        err "1b cloudflared: 4 pokušaja, log: $CLOUD_LOG"
        err "1c localhost.run: nc port 22 + ssh -R, log: $SSH_LOG"
        err "Plan B (ne probam sam): (1) hot-spot sa telefona — druga javna IP"
        err "adresa zaobilazi rate-limit/blokade; (2) sopstveni VPS sa"
        err "'bore server --secret ...' ili cloudflared named tunnel-om;"
        err "(3) ESP32 na WiFi mrežu laptopa (izmena sketcha, bez tunela)."
        exit 1
      fi
    fi ;;
esac

# =============================================================================
# 1d — gotove linije za secrets.h (SA navodnicima!) + rezerva preko getent
# =============================================================================
HOST="${URL#https://}"; HOST="${HOST%%/*}"

log ""
log "=== TUNEL RADI ==="
log "URL: $URL"
log ""
log "getent hosts $HOST:"
getent hosts "$HOST" || log "  (lokalni DNS ne rešava — ESP32 koristi DNS svoje mreže, ne ovaj)"
log ""
log "=== Upiši ovo u firmware/esp32-gateway/secrets.h (SA navodnicima!) ==="
printf '#define BACKEND_EVENTS_URL    "%s/api/events"\n' "$URL"
printf '#define BACKEND_HEARTBEAT_URL "%s/api/heartbeat"\n' "$URL"
log "=== Kraj linija za secrets.h ==="
log ""
log "Posle upisa: flešuj ESP32 (isti sketch, menja se samo secrets.h)."
if [ "$TUNEL_REUSED" = "1" ]; then
  log "Napomena: korišćen je već postojeći tunel (PID $TUNEL_PID) — ova skripta ga NE gasi."
else
  log "Ostajem u prvom planu dok tunel radi; Ctrl+C gasi tunel (PID $TUNEL_PID)."
  log "Ako tunel umre, skripta to prijavljuje → novo pokretanje = NOVI URL"
  log "→ ažuriraj secrets.h i ponovo flešuj ESP32."
fi

# =============================================================================
# Pratimo tunel u prvom planu (smrt tunela = prijava + izlaz)
# =============================================================================
while :; do
  if [ -n "$TUNEL_PID" ] && ! kill -0 "$TUNEL_PID" 2>/dev/null; then
    err "tunel (PID $TUNEL_PID) je PRESTAO da radi; poslednje iz logova:"
    tail -n 10 "$CLOUD_LOG" 2>/dev/null >&2 || true
    tail -n 10 "$SSH_LOG" 2>/dev/null >&2 || true
    err "ponovo pokreni skriptu: NOVI URL → secrets.h + refleš ESP32."
    exit 1
  fi
  sleep 5
done
