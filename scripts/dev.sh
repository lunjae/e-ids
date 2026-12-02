#!/usr/bin/env bash
# E-IDS dev skripta — pokreće backend (Go, :8080) i frontend (Vite, :5173) zajedno.
#
# Upotreba:
#   ./scripts/dev.sh          # pokreni oboje
#   Ctrl+C                    # ugasi oboje
#
# Zavisnosti: go, node/npm. Ako frontend/node_modules ne postoji, radi npm install.
#
# Napomena: backend se pokreće iz KORENA repozitorijuma (ne iz backend/),
# jer config.Load() i default putanja baze (backend/eids.db) pretpostavljaju
# cwd = repo root (vidi backend/internal/config/config.go i backend/.env.example).
set -euo pipefail
set -m  # svaki background job dobija svoju proces-grupu (sigurno gašenje stabla procesa)

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# --- boje (ne boji ako izlaz nije terminal) ---
if [ -t 1 ]; then
  C_BE=$'\033[36m'; C_FE=$'\033[35m'; C_RST=$'\033[0m'
else
  C_BE=''; C_FE=''; C_RST=''
fi

# --- provera alata ---
command -v go   >/dev/null 2>&1 || { echo "greška: go nije instaliran" >&2; exit 1; }
command -v node >/dev/null 2>&1 || { echo "greška: node nije instaliran" >&2; exit 1; }
command -v npm  >/dev/null 2>&1 || { echo "greška: npm nije instaliran" >&2; exit 1; }

# --- frontend zavisnosti ---
if [ ! -d "$ROOT/frontend/node_modules" ]; then
  echo "frontend/node_modules ne postoji → npm install..."
  (cd "$ROOT/frontend" && npm install)
fi

# --- build backenda (modul je u backend/, ali server se pokreće iz korena) ---
BUILD_DIR="$(mktemp -d)"
BIN="$BUILD_DIR/eids-server"
echo "kompajliranje backenda (go build)..."
( cd "$ROOT/backend" && go build -o "$BIN" ./cmd/server )

# --- pokretanje ---
BE_PID=""
FE_PID=""

cleanup() {
  trap - EXIT INT TERM
  echo
  echo "gašenje backend i frontend procesa..."
  # 1) grupno: svaki background job ima svoju proces-grupu (celo stablo:
  #    npm→node/vite, server) — leader-i su u jobs -p.
  for g in $(jobs -p 2>/dev/null); do
    kill -- "-$g" 2>/dev/null || true
  done
  # 2) rezerva: direktno na oba pipeline-a ($! = poslednji član).
  for pid in "$FE_PID" "$BE_PID"; do
    [ -n "$pid" ] || continue
    kill "$pid" 2>/dev/null || true
  done
  wait 2>/dev/null || true
  rm -rf "$BUILD_DIR"
}
trap cleanup EXIT INT TERM

# Lokalni IP — taj IP mora stajati u firmware/esp32-gateway/secrets.h
# (BACKEND_*_URL), inač gateway ne može da dođe do backend-a.
LOCAL_IP="$(ip -4 route get 1.1.1.1 2>/dev/null | awk '{for(i=1;i<NF;i++) if($i=="src") print $(i+1)}' | head -1)"

echo "backend  → http://localhost:8080  (Go: backend/cmd/server)"
echo "frontend → http://localhost:5173  (Vite; /api i /ws se proxy-ju na backend)"
echo "lokalni IP → ${LOCAL_IP:-nepoznat}  (mora se poklapati sa BACKEND_*_URL u secrets.h)"
echo

# sed -u (GNU): bez bafera — izlaz se vidi odmah i kad je stdout fajl.
( cd "$ROOT" && exec "$BIN" ) 2>&1 | sed -u "s/^/${C_BE}[backend]${C_RST} /" &
BE_PID=$!

( cd "$ROOT/frontend" && npm run dev ) 2>&1 | sed -u "s/^/${C_FE}[frontend]${C_RST} /" &
FE_PID=$!

# Čekaj da PRVI od dvojice umerete (ili Ctrl+C) → cleanup ugasi oboje.
wait -n "$BE_PID" "$FE_PID" 2>/dev/null || true
