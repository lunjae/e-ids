# backend/internal — struktura paketa

| Paket | Fajl | Uloga |
|---|---|---|
| `config` | `config.go` | Učitavanje `backend/.env` + okruženja (`EIDS_*`); nema zavisnosti |
| `store` | `store.go` | SQLite preko `modernc.org/sqlite` (bez CGo-a), šema, `InsertEvent`, `ListEvents`, `Stats` |
| `classify` | `classify.go` | Validacija zatvorenih enuma (`status`, `reason`), normalizacija, izvedeno polje `layer` |
| `ingest` | `handler.go` | `POST /api/events`, `POST /api/heartbeat`; **nezavisna druga HMAC provera**; WebSocket broadcast |
| `api` | `api.go`, `ws.go` | `GET /api/events`, `GET /api/stats`, `GET /ws` (gorilla/websocket) |

Tok Event-a:

```
ESP32 POST JSON ──▶ ingest.Handler
                      ├─ 2. HMAC provera (EIDS_HMAC_KEY, isto pravilo kao ESP32)
                      ├─ classify.Normalize (enumi, layer)
                      ├─ store.InsertEvent (SQLite, received_at)
                      └─ hub.Broadcast → {"type":"event","data":{...}}
React ◀── GET /api/events, GET /api/stats ── api.Server
```

Napomena: zatečeni fajl `README.,md` (pogrešno ime, sa zarezom) obrisan je
tokom audit-a (bio je prazan) — ovaj fajl je njegov naslednik.

Ugovori: `docs/api.md` (obavezno držati ažurnim) i
`shared/protocol/event.schema.json`.
