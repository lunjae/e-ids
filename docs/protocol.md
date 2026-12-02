# Protokol — UART formati (Arduino ↔ STM32 ↔ ESP32)

Ovo je "izvor istine" za format poruka na UART liniji. Menja se samo ovde,
pa se promena ručno prenosi u sve tri firmware strane.

## 1. Poruka senzora (Arduino → STM32)

```
ID=01;SEQ=15;TYPE=DATA;VALUE=25.4;CRC=AB12
```

| Polje | Tip | Opis |
|---|---|---|
| ID | string, 2 cifre | identifikator uređaja/senzora |
| SEQ | uint16 | monotono rastući brojač (replay zaštita) |
| TYPE | enum | trenutno samo `DATA` |
| VALUE | float, 1 decimala | vrednost senzora |
| CRC | hex, 4 cifre | CRC-16/CCITT (poly 0x1021, init 0xFFFF) nad delom pre `;CRC=` |

CRC hvata slučajne greške, ne i namernu izmenu — zato HMAC u sekciji 3.

## 2. Event (STM32 → ESP32)

```
EVT=ACCEPT;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.4
EVT=REJECT;REASON=CRC;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.1
EVT=REJECT;REASON=MALFORMED
```

| Polje | Tip | Opis |
|---|---|---|
| EVT | enum | `ACCEPT` / `REJECT` |
| REASON | enum (samo kod REJECT) | `CRC`, `MALFORMED`, `REPLAY`, `UNKNOWN_ID`, `RATE_LIMIT` |
| MSG | string (opciono) | originalna poruka bez CRC dela, ako je dostupna |

## 3. Autentikovani event (STM32 → ESP32) — Faza 4+

Dodaje se MAC polje: `HMAC-SHA256` nad **delom event linije pre `";MAC="`**
(skraćen na 4 bajta = 8 hex karaktera zbog UART propusnog opsega i RAM budžeta):

```
EVT=ACCEPT;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.4;MAC=9F3A2B1C
```

**Zašto brojač (HOTP stil), a ne vreme (TOTP stil):**
Razmatrana je varijanta gde se sifra generiše iz trenutnog vremena
(npr. HH:MM), uz sinhronizaciju preko NTP-a (ESP32 → STM32). Odbačeno zbog:
- potrebe za prozorom tolerancije (desinhronizacija satova), što otvara
  mali ali realan replay prozor
- nove linije poverenja: STM32 bi morao da veruje vremenu koje mu šalje
  ESP32, čime se isti problem (poverenje bez provere) samo premešta

Umesto toga koristi se **SEQ brojač + deljeni ključ**:
- `MAC = HMAC-SHA256(key, deo_linije_pre_";MAC=")[:4 bajta]`
  (potpisuje se **deo event linije pre `;MAC=` polja**, tj. celo
  `EVT=...[;REASON=...][;MSG=...]` — vidi `shared/protocol/protocol.json`;
  stara formula `SEQ || EVT || REASON || MSG` bila je pogrešna)
- ESP32 prihvata samo ako je MAC ispravan **i** `SEQ` veći od poslednjeg
  prihvaćenog SEQ (replay zaštita bez potrebe za satom)
- Ako ESP32 izgubi stanje (restart), prihvata prvi sledeći validan MAC i
  od njega nastavlja — brojač samo mora rasti, ne mora biti "na sekundu"
  usklađen

Ako MAC ne prođe proveru na ESP32 strani, event se tretira kao
`REASON=AUTH` i NE uveća se `accepted` brojač — ide u poseban `spoofed`
brojač (vidi api.md).

## 4. Ključ (lab verzija)

Deljeni HMAC ključ je hardkodiran identično na STM32 i ESP32 strani (van
verzione kontrole — drži se u lokalnom `secrets.h`/`.env`, ne u gitu).
Poznato ograničenje, ne rešenje za produkciju.

## 5. ACK (opciono, obe linije)

```
ACK=15
```

Potvrđuje prijem poruke sa datim SEQ. Trenutno NIJE pokriveno MAC-om —
poznato ograničenje, napadač teoretski može ubaciti lažan ACK i poremetiti
retransmisionu logiku. Dovoljno za lab, treba navesti u ograničenjima.