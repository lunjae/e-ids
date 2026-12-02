# Tunel: ESP32 gateway (10.10.23.x) → backend (10.10.128.178:8080)

ESP32 gateway je na kablu u podmreži `10.10.23.x` (gateway `10.10.23.1`),
Go backend radi na ovom računaru (`10.10.128.178:8080`, WiFi, druga podmreža).
Mreža **NE rutira** međusobno (mereno: `ping 10.10.23.1` i `ping 10.10.23.4`
sa laptopa = 100% loss), pa je direktna veza isključena. Rešenje je **tunnel**:
oba uređaja prave samo **izlazne** konekcije ka javnom serveru i tamo se sastaju.

## Pokretanje

```bash
# 1. backend mora da radi (u drugom terminalu):
./scripts/dev.sh

# 2. tunel (ostaje u prvom planu; Ctrl+C gasi):
./scripts/tunnel/start_tunnel.sh                      # auto redosled
./scripts/tunnel/start_tunnel.sh --provider cloudflared
./scripts/tunnel/start_tunnel.sh --provider localhostrun
```

Redosled u `auto` režimu:

1. **1a** — `curl -fsS http://localhost:8080/api/stats`; ako backend ne
   odgovara, skripta izlazi sa greškom (pokreni `dev.sh`).
2. **1b** — cloudflared quick tunnel (HTTPS). Ako Cloudflare vrati
   **429 (Tunnelstore request failed)**, čeka 30/60/120s (max 4 pokušaja,
   naizmenično podrazumevani protokol i `--protocol http2`). Ako već radi
   zdrav tunel, skripta ga **iskoristi** umesto da troši rate-limit.
3. **1c** — localhost.run preko SSH porta 22:
   `ssh -R 80:localhost:8080 nokey@localhost.run` (HTTPS na javnoj strani).
4. **1d** — skripta **odštampa gotove linije za `secrets.h`** (sa navodnicima)
   i `getent hosts <hostname>` kao rezervu. **Ne dira `secrets.h` sama.**

Skripta testira svaki URL sa `curl -fsS --max-time 10 "$URL/api/stats"` i
priznaje ga **samo ako vrati JSON backend-a** (`"schema_version"`).

## Svaki restart tunela = NOVI URL → secrets.h + refleš ESP32

- Quick tunnel i localhost.run daju **novi URL pri svakom pokretanju**
  (a i tunel može da umre sam od sebe — quick tunnel **nema garanciju
  dostupnosti**).
- Skripta na izlazu ispiše tačne linije; upiši ih u
  `firmware/esp32-gateway/secrets.h`:

```c
#define BACKEND_EVENTS_URL    "https://NOVI-URL/api/events"
#define BACKEND_HEARTBEAT_URL "https://NOVI-URL/api/heartbeat"
```

- Zatim **flešuj ESP32** (isti sketch, menja se samo `secrets.h`).
- Firmware **nema retry** — poruke poslute na stari URL su izgubljene.

## Bezbednosna ograničenja

- **Javni URL** — bilo ko sa interneta može da šalje `POST /api/events` i
  `POST /api/heartbeat`, i da čita `GET /api/events` / `GET /api/stats`.
- **Bez TLS-a na backend strani** — tunel javlja `https://`, ali do backend-a
  ide običan HTTP preko loopback-a; ESP32 koristi `setInsecure()` u
  `backend_client.cpp`, dakle **ne proverava identitet servera** (demo
  tunel, bez CA u firmwareu).
- **Jedina zaštita backend-a je HMAC provera** (`EIDS_HMAC_KEY`), ali je
  **trenutno ISKLJUČENA** — ne postoji `backend/.env` (vidi
  `backend/.env.example`). Dok HMAC nije uključen, backend veruje svakom
  ko pošalje validan JSON.
- `X-EIDS-Token`: gateway **ume** da pošalje header (`BACKEND_AUTH_TOKEN` u
  `secrets.h`), ali backend ga **ne validira** (samo ga CORS dozvoljava).

## Zašto se bore ne koristi

Merena blokada sa ove mreže (ne pretpostavka):

```
$ nc -zv -w 5 bore.pub 7835
nc: connect to bore.pub (159.223.110.159) port 7835 (tcp) timed out: Operation now in progress
nc: connect to bore.pub (2604:a880:400:d1:0:4:822c:e001) port 7835 (tcp) failed: Network is unreachable
exit code: 1
```

- IPv4: izlazni port **7835 je blokiran** (timeout = filtriran).
- IPv6: mreža nema IPv6 put (`Network is unreachable`).
- Bore klijent **ne može da promeni kontrolni port**, pa `bore local ... --to
  bore.pub` uvek pokušava 7835 → `could not connect ... timed out`.

**Povratak bore-a uz sopstveni VPS** (ako ikad zatreba):

```bash
# na VPS-u (javni IP):
bore server --secret "$BORE_SECRET" --min-port 1024 --max-port 65535

# ovde (prvo proveri da port prolazi: nc -zv -w 5 <VPS_IP> 443):
BORE_SECRET=... bore local 8080 --to <VPS_IP> --port 443
```

Port/hostname se čita iz izlaza `bore local`, pa ide u `secrets.h` kao i
gore (obavezno sa navodnicima).

## Legacy: `scripts/tunnel.sh`

Starija skripta koja osim tunela **upisuje URL i u `secrets.h`** (sed).
Prepravljen joj je bug sa navodnicima; za svakodnevno korišćenje radije
koristi `scripts/tunnel/start_tunnel.sh` (ne dira `secrets.h`).
