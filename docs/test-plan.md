# Test plan — detekcija i pentest

## 1. Funkcionalni testovi (Arduino → STM32)

| Test | Očekivano ponašanje |
|---|---|
| Validna poruka | Zelena LED (PC9) treperi, `EVT=ACCEPT` |
| Pogrešan CRC | Plava LED (PC8), `EVT=REJECT;REASON=CRC` |
| Malformed (bez `;CRC=`) | `EVT=REJECT;REASON=MALFORMED` |
| Replay (ponovljen SEQ) | `EVT=REJECT;REASON=REPLAY` |
| Nepoznat ID | `EVT=REJECT;REASON=UNKNOWN_ID` |
| Flood (visoka učestalost) | `EVT=REJECT;REASON=RATE_LIMIT` nakon praga |

## 2. HMAC/granica poverenja (direktna injekcija na STM32↔ESP32 liniju)

Izvodi se fizičkim kačenjem FTDI na IO32 (STM32 TX isključen), scripта
`scripts/pentest/uart_inject.py`.

| Test | Ulaz | Očekivano |
|---|---|---|
| Nerealna vrednost senzora | `EVT=ACCEPT;MSG=...VALUE=9999.9` bez MAC-a | ESP32 odbacuje, `reason=auth`, `spoofed++` |
| Lažno "čišćenje" statistike | niz lažnih `EVT=ACCEPT` bez MAC-a | isto, ni jedan ne uveća `accepted` |
| Bez `;MAC=` polja | poruka identična legitimnoj, bez MAC-a | odbačeno, `reason=auth` |
| Validan MAC, star SEQ | ponovljen prethodni (SEQ, MAC) par | odbačeno, `reason=replay` (ne auth) |
| Bez `\n` ikad | 199+ karaktera bez newline | linija se nikad ne obrađuje, bafer se ne prelama (proveriti `buf.length()<200` granicu) |

**Ključna metrika:** `spoofed` brojač u `/api/stats` treba da raste tačno
onoliko puta koliko je lažnih poruka ubačeno — ovo je glavni dokaz da je
granica poverenja zatvorena.

## 3. Mrežni/HTTP pentest (ESP32 i/ili Go backend)

| Test                            | Alat                                    | Očekivano / šta se meri                                            |
| ------------------------------- | --------------------------------------- | ------------------------------------------------------------------ |
| Port/servis scan                | `nmap -sS -sV -p-`                      | koji portovi otvoreni, banner info                                 |
| Predug zahtev                   | `curl` sa 5000+ karaktera u putanji     | da li server puca ili samo vraća grešku                            |
| Čudne metode/headeri            | `curl -X TRACE`, dugačak `Host:` header | ponašanje, da li curi memorija                                     |
| Slowloris                       | `slowhttptest`                          | broj paralelnih konekcija pre nego što server prestane da odgovara |
| SYN flood (samo lokalna mreža!) | `scapy`                                 | da li ESP32/Go ostaju dostupni                                     |

## 4. Evaluacija (kvantitativno)

Skripta `scripts/eval/run_attack_suite.py` pušta poznat broj poruka svakog
tipa napada i meri:

- **Detection rate** po tipu napada (koliko % ispravno klasifikovano)
- **False positive rate** (validne poruke pogrešno odbačene)
- **False negative rate** (napadi koji su prošli kao ACCEPT)
- **Latencija** od slanja do `EVT=` odgovora
- **Maksimalna propusnost** pre gubitka poruka (flood test)
- **Poređenje slojeva zaštite:** CRC-only vs CRC+SEQ vs CRC+SEQ+HMAC —
  pokazuje koliko svaki sloj doprinosi

Rezultati se čuvaju u Go backend SQLite bazi i mogu se izvući preko
`GET /api/events` sa filterima za naknadnu analizu.