# API ugovor — ESP32 ↔ Go backend ↔ React frontend

## Pregled poruka

| # | Naziv | Pravac | Transport | Trigger |
|---|---|---|---|---|
| 1 | Event | ESP32 → Go | HTTP POST `/api/events` | svaka primljena UART linija |
| 2 | Heartbeat | ESP32 → Go | HTTP POST `/api/heartbeat` | svakih ~10s |
| 3 | Lista događaja | React → Go | HTTP GET `/api/events` | učitavanje/paginacija |
| 4 | Statistika | React → Go | HTTP GET `/api/stats` | učitavanje/periodični refresh |
| 5 | Live push | Go → React | WebSocket `/ws` | odmah po novom eventu |
| 6 | Status lanca | React → Go | HTTP GET `/api/chain-status` | periodični refresh (~2 s) |

Svaka poruka nosi `"schema_version": 1` — menja se samo uz dogovor, stari
i novi klijenti moraju moći da koegzistiraju.

## 1. Event — `POST /api/events`

```json
{
  "schema_version": 1,
  "event_id": "evt_000123",
  "device_uptime_ms": 48213,
  "source": "stm32",
  "status": "accept",
  "reason": null,
  "mac_valid": true,
  "message": {
    "id": "01",
    "seq": 15,
    "type": "DATA",
    "value": 25.4
  },
  "raw_line": "EVT=ACCEPT;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.4;MAC=9F3A2B1C"
}
```

- `status`: enum `"accept" | "reject"`
- `reason`: `null | "crc" | "malformed" | "replay" | "unknown_id" | "rate_limit" | "auth"`
  (`"auth"` = MAC provera nije prošla — pokušaj zaobilaženja STM32)
- `mac_valid`: bool, rezultat provere na ESP32 strani
- `device_uptime_ms`: `millis()` sa ESP32, NIJE pouzdano vreme (resetuje se
  na restart) — Go backend dodaje svoje `received_at` (vidi dole)
- `raw_line`: original, uvek se čuva radi debagovanja parsinga

**Odgovor Go backenda:**
```json
{ "received": true, "received_at": "2026-11-25T14:03:12Z" }
```

## 2. Heartbeat — `POST /api/heartbeat`

```json
{
  "schema_version": 1,
  "uptime_s": 3600,
  "ip": "192.168.0.42",
  "free_heap": 182344
}
```

## 3. Lista događaja — `GET /api/events?limit=50&status=reject&reason=auth`

Query parametri opcioni, svi filteri se mogu kombinovati.

```json
{
  "events": [ /* niz Event objekata, isti oblik kao #1, plus received_at */ ],
  "total": 342
}
```

## 4. Statistika — `GET /api/stats`

```json
{
  "schema_version": 1,
  "accepted": 310,
  "rejected": 32,
  "spoofed": 5,
  "by_reason": {
    "crc": 10,
    "malformed": 2,
    "replay": 8,
    "unknown_id": 5,
    "rate_limit": 2,
    "auth": 5
  },
  "last_event_at": "2026-11-25T14:03:12Z"
}
```

`spoofed` je poseban brojač za `reason: "auth"` — najvažnija metrika za
pentest deo projekta (koliko puta je neko pokušao da zaobiđe STM32).

## 5. WebSocket push — `/ws`

```json
{ "type": "event", "data": { /* Event objekat */ } }
```

Dodatni tipovi mogu se dodati kasnije (`"type": "stats_update"`) bez
lomljenja postojećih klijenata — React ignoriše nepoznate `type` vrednosti.

## 6. Status lanca — `GET /api/chain-status`

Dijagnostika „gde prvo puca" — računa se **isključivo iz podataka koje
backend već prima** (§1 eventi, §2 heartbeat), bez izmena firmvera i
protokola. Pragovi su konstante u `internal/store` (`HeartbeatTimeoutS`,
`EventTimeoutS`).

```json
{
  "schema_version": 1,
  "esp32_net": "ok",
  "stm32_link": "ok",
  "first_break": null,
  "heartbeat_age_s": 3.2,
  "event_age_s": 1.7
}
```

- `esp32_net`: `"ok"` ako je poslednji heartbeat mlađi od 25 s, inače
  `"down"` — vredno i kad heartbeat nikad nije stigao
- `stm32_link`: `"ok"` ako je poslednji event mlađi od 15 s, `"silent"` ako
  je stariji ili ga nema. Ocenuje se **samo kad je `esp32_net` `"ok"`**; kad
  je `"down"`, čvor se ne može oceniti i dobija `"unknown"`
- `first_break`: `"esp32_net" | "stm32_link" | null` — prvi nizvodni čvor
  koji ne radi, `null` kad lanac radi
- `heartbeat_age_s` / `event_age_s`: starost u sekundama, `null` = nikad
  nije stiglo

Arduino i STM32 se iz ovih podataka ne mogu razlikovati — spajaju se u jedan
čvor `stm32_link` (Arduino/STM32 (UART)).

**Granica interpretacije:** ako ESP32 ne može da dođe do backenda, backend
vidi samo da heartbeat ne stiže. Uzrok (mreža, napajanje, firmver) se iz
ovih podataka ne može razlikovati.

## Globalna pravila

- Vreme: `received_at` je uvek Go backend-ov Unix/ISO čas (pouzdan izvor),
  `device_uptime_ms` je informativan, nikad se ne koristi za sortiranje/replay
- Nepoznata polja u JSON-u se ignorišu, ne izazivaju grešku parsiranja
  (važi za ESP32, Go i React)
- Enumi (`status`, `reason`) su fiksirani ovde — ne izmišljaju se nove
  vrednosti u kodu bez ažuriranja ovog fajla