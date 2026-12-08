# E-IDS — Embedded Intrusion Detection System

Lab koji simulira i testira lanac **napadač → detektor → gateway → backend → dashboard**,
uz eksplicitnu granicu poverenja između STM32 i ESP32 (HMAC + brojač).

```
Arduino Uno ──UART──▶ STM32F100xB ──UART──▶ ESP32 (WT32-ETH01) ──HTTP POST──▶ Go backend ──REST/WS──▶ React
 (napadač)            (detektor)             (gateway)                        (SQLite)
```

| Komponenta      | Putanja                                           | Uloga                                                |
| --------------- | ------------------------------------------------- | ---------------------------------------------------- |
| Dokumentacija   | `docs/`                                           | PROJECT, protocol, api, wiring, test-plan            |
| Arduino napadač | `firmware/arduino-attacker/attacker/attacker.ino` | validne / replay / bad-CRC / flood poruke            |
| STM32 detektor  | `firmware/stm32-detector/`                        | CRC-16, SEQ/replay, rate limit, HMAC potpis          |
| ESP32 gateway   | `firmware/esp32-gateway/`                         | MAC + SEQ provera, HTTP POST Event JSON-a            |
| Go backend      | `backend/`                                        | prijem, SQLite, druga HMAC provera, REST + WebSocket |
| React frontend  | `frontend/`                                       | EventLog, StatsPanel, AttackChart                    |
| Protokol        | `shared/protocol/`                                | mašinski čitljiv ugovor + JSON Schema + vektori      |
| Referenca       | `tools/crc16_hmac_ref.py`                         | CRC16 + skraćeni HMAC (izvor istine)                 |
| Pentest         | `scripts/pentest/`                                | uart_inject, http_fuzz, slowloris                    |
| Evaluacija      | `scripts/eval/run_attack_suite.py`                | detection rate, FPR/FNR, latencija, slojevi          |

## Brzi start

```sh
# 1) tajne (nikad u git)
cp firmware/stm32-detector/Core/Inc/secrets.example.h firmware/stm32-detector/Core/Inc/secrets.h
cp firmware/esp32-gateway/secrets.example.h   firmware/esp32-gateway/secrets.h
cp backend/.env.example                       backend/.env
#    -> HMAC_KEY / EIDS_HMAC_KEY moraju biti IDENTIČNI na sva tri mesta

# 2) backend (Go + modernc.org/sqlite, bez CGo-a)
cd backend && go run ./cmd/server          # http://localhost:8080

# 3) frontend (React + Vite)
cd frontend && npm install && npm run dev  # http://localhost:5173

# 4) STM32 firmware (arm-none-eabi-gcc)
cd firmware/stm32-detector && make         # build/ u .gitignore

# 5) provera referentnim alatom (CRC i MAC moraju biti identični svuda)
python3 tools/crc16_hmac_ref.py crc "ID=01;SEQ=15;TYPE=DATA;VALUE=25.4"   # 81A7
```

## Kritične konzistentnosti (najčešći razlozi ne rada lanca)

1. **Baud rate**: Arduino `BAUD` == STM32 `huart1.Init.BaudRate`; STM32
   `huart2` == ESP32 `LINK_BAUD` (podrazumevano 115200).
2. **CRC**: identičan algoritam svuda — proveri sa
   `python3 tools/crc16_hmac_ref.py crc "<deo pre ;CRC=>"`
3. **MAC**: `HMAC-SHA256(kljuc, deo_linije_pre_"MAC=")[:4 bajta]` → 8 hex;
   ključ identičan u oba `secrets.h` i `backend/.env`.
4. **SEQ**: proverava se po ID-u; MAC provera ide PRE SEQ provere
   (`auth` ≠ `replay`).

## Tajne

`secrets.h`, `*.env`, `backend/*.db` ne smeju u git. Šabloni su
`*.example.h` / `.env.example` sa placeholder ključem. Trenutno je zaštita
dodata i u `.git/info/exclude` lokalno — **`.gitignore` još nema ove
patern-e (vidi izveštaj o auditu, tačka .gitignore)**.

## Otvoreno pitanje (nije rešeno ovim auditom)

Arduino TX je 5V, STM32 PA10 — pre direktne veze proveriti u datasheet-u
STM32F100xB tabelu pinova, kolona I/O Level (FT = 5V tolerant).
Detalji: `docs/wiring.md` §Nivo napona.
