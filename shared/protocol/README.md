# shared/protocol — mašinski čitljiv ugovor o protokolu

Ovaj direktorijum je **izvor istine za alate i klijente** (Go backend, React,
skripte, test vektore). Prozna dokumentacija ostaje u `docs/protocol.md` i
`docs/api.md` — ako se ne slažu, fajlovi ovde opisuju ono što kod implementira,
a neslaganje se prijavljuje u izveštaju o auditu.

| Fajl | Sadržaj |
|---|---|
| `protocol.json` | UART formati (Arduino→STM32, STM32→ESP32), CRC i MAC parametri, enumi, test vektori |
| `event.schema.json` | JSON Schema (draft-07) za Event objekat iz `POST /api/events` |

## Ključna pravila

1. **CRC**: CRC-16/CCITT-FALSE (`poly 0x1021`, `init 0xFFFF`, bez refleksije,
   bez xorout-a) nad delom linije pre `;CRC=`, prikaz kao 4 velika hex karaktera.
2. **MAC**: `HMAC-SHA256(kljuc, deo_linije_pre_"MAC=")[:4 bajta]` → 8 hex
   karaktera, velika slova. Ključ je identičan na STM32, ESP32 i Go backendu.
3. **SEQ**: na ESP32 se proverava **po ID-u** (mora rasti); posle restarta
   prihvata se prvi sledeći validan MAC.
4. **Redosled provera na gateway-u**: MAC → (auth/spoofed) pa tek onda SEQ
   → (replay). MAC nikad ne prelazi u `reason=replay` i obrnuto.
5. **Enumi** (`status`, `reason`) su zatvoreni skupovi — nove vrednosti
   zahtevaju ažuriranje `docs/api.md`, `event.schema.json` i koda.

## Provera referentnim alatom

```sh
python3 tools/crc16_hmac_ref.py crc "ID=01;SEQ=15;TYPE=DATA;VALUE=25.4"   # -> 81A7
python3 tools/crc16_hmac_ref.py mac --key "$EIDS_HMAC_KEY" \
    "EVT=ACCEPT;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.4"                    # -> FE0D3208
python3 tools/crc16_hmac_ref.py verify --key "$EIDS_HMAC_KEY" \
    "EVT=ACCEPT;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.4;MAC=FE0D3208"       # -> OK
```
