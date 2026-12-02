#!/usr/bin/env bash
# E-IDS tunnel skripta — javni HTTPS tunnel preko cloudflared quick tunnel-a.
#
# Zašto: ESP32 gateway (10.10.23.x) i laptop (10.10.128.x) su u različitim
# podmrežama koje međusobno ne komuniciraju. bore.pub je nedostupan sa ove
# mreže (test: TCP 7835 ne prolazi), pa oba uređaja kače ka JAVNOM tunnel
# serveru — izlazne konekcije rade sa obe strane.
#
# Upotreba:
#   ./scripts/tunnel.sh      # podigne tunnel, upiše URL u secrets.h, proveri vezu
#
# VAŽNO: quick tunnel daje NOVI URL pri svakom pokretanju → posle svakog
# pokretanja treba reflešovati ESP32 (samo secrets.h se menja, sketch isti).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LOG=/tmp/opencode/eids-tunnel.log
CF="${HOME}/.local/bin/cloudflared"
SECRETS="$ROOT/firmware/esp32-gateway/secrets.h"

# --- provere ---
[ -x "$CF" ] || { echo "greška: cloudflared nije na $CF (vidi README tunela)" >&2; exit 1; }
[ -f "$SECRETS" ] || { echo "greška: nema $SECRETS" >&2; exit 1; }
mkdir -p "$(dirname "$LOG")"

if curl -s -m 2 http://localhost:8080/api/stats >/dev/null 2>&1; then
  echo "backend na :8080          → OK"
else
  echo "UPOZORENJE: backend ne odgovara na :8080 — pokreni ./scripts/dev.sh prvo" >&2
fi

# --- postoji li već zdrav tunnel? (svako novo kreiranje troši Cloudflare
#     rate-limit za quick tunnel-e → 429, pa prvo pokušaj da iskoristiš postojeći) ---
PAT="cloudflared tunnel --url http://localhost:8080"
URL=""
if pgrep -f "$PAT" >/dev/null 2>&1; then
  URL="$(grep -oE 'https://[a-z0-9-]+\.trycloudflare\.com' "$LOG" 2>/dev/null | head -1 || true)"
  [ -n "$URL" ] && echo "tunnel već radi           → $URL (koristim postojeći)"
fi

# --- podigni novi tunnel (sa ponavljanjem zbog 429 rate-limita) ---
if [ -z "$URL" ]; then
  pkill -f "$PAT" 2>/dev/null || true
  sleep 1

  for attempt in 1 2 3; do
    rm -f "$LOG"
    setsid nohup "$CF" tunnel --url http://localhost:8080 --no-autoupdate \
      > "$LOG" 2>&1 < /dev/null &
    echo "podizanje tunela (pokušaj $attempt/3)..."

    for _ in $(seq 1 30); do
      if ! pgrep -f "$PAT" >/dev/null 2>&1; then
        URL=""   # cloudflared je izašao (greška) — odbaci eventualni URL
        break
      fi
      URL="$(grep -oE 'https://[a-z0-9-]+\.trycloudflare\.com' "$LOG" 2>/dev/null | head -1 || true)"
      [ -n "$URL" ] && break
      sleep 1
    done
    [ -n "$URL" ] && break

    if grep -q "429" "$LOG" 2>/dev/null; then
      echo "  Cloudflare rate-limit (429) — čekam 30s pa ponavljam..."
      sleep 30
    else
      break
    fi
  done

  if [ -z "$URL" ]; then
    echo "greška: tunnel se nije podigao. Log:" >&2
    tail -n 20 "$LOG" >&2 || true
    exit 1
  fi
fi
echo "tunnel URL                → $URL"

# --- upiši URL u secrets.h (obe linije) ---
# Makro se normalizuje na MNOŽINU BACKEND_EVENTS_URL — backend_client.cpp
# koristi tu verziju (jednina = greška pri kompajliranju).
sed -i -E \
  -e 's|#define BACKEND_EVENT[S]?_URL[[:space:]]+"[^"]*"|#define BACKEND_EVENTS_URL    "'"$URL"'/api/events"|' \
  -e 's|#define BACKEND_HEARTBEAT_URL[[:space:]]+"[^"]*"|#define BACKEND_HEARTBEAT_URL "'"$URL"'/api/heartbeat"|' \
  "$SECRETS"
grep -n "BACKEND_EVENTS_URL\|BACKEND_HEARTBEAT_URL" "$SECRETS" | sed 's/^/secrets.h  → /'

# obavezna provera: OBE linije moraju da sadrže tunnel URL
if ! grep "BACKEND_EVENTS_URL" "$SECRETS" | grep -q "$URL" ||
   ! grep "BACKEND_HEARTBEAT_URL" "$SECRETS" | grep -q "$URL"; then
  echo "greška: secrets.h nije kompletno ažuriran (BACKEND_EVENTS_URL mora biti MNOŽINA!)" >&2
  exit 1
fi

# --- krajnja provera: javni URL stvarno ide do backend-a ---
# Kampus DNS ponekad ne rešava *.trycloudflare.com → DoH + --resolve zaobilazi.
# DoH zapis treba nekoliko sekundi da se propagira nakon kreiranja tunela.
HOST="${URL#https://}"; HOST="${HOST%%/*}"
IP=""
for _ in $(seq 1 10); do
  IP="$(curl -s -m 10 -H 'accept: application/dns-json' \
        "https://cloudflare-dns.com/dns-query?name=${HOST}&type=A" \
        | grep -oE '"data":"[0-9.]+"' | head -1 | cut -d'"' -f4 || true)"
  [ -n "$IP" ] && break
  sleep 2
done
if [ -n "$IP" ]; then
  RESP="$(curl -s -m 15 --resolve "${HOST}:443:${IP}" "$URL/api/stats" || true)"
else
  RESP="$(curl -s -m 15 "$URL/api/stats" || true)"
fi
if echo "$RESP" | grep -q '"schema_version"'; then
  echo "provera preko tunela       → OK: $RESP"
else
  echo "greška: javni URL ne vraća backend odgovor: ${RESP:-prazno}" >&2
  exit 1
fi

echo
echo "Gotovo. Sledeći korak: reflešuj ESP32 (secrets.h je ažuriran, sketch isti)."
echo "Napomena: ako cloudflared umre, URL se menja → ponovo ./scripts/tunnel.sh + refleš."
