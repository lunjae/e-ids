clewar
# Veze, naponi i napajanje

## Programiranje ploča

| Ploča                    | Kako se programira             | Napomena                                                                |
| ------------------------ | ------------------------------ | ----------------------------------------------------------------------- |
| Arduino Uno              | USB kabl                       | komunikacija preko hardverskog Serial-a (TX = pin 1), ne SoftwareSerial |
| STM32F100RBT6B           | mini-USB (ugrađeni ST-LINK/V1) | V1 je star, na Windowsu pravi probleme, na Archu radi sa `st-flash`     |
| ESP32-ETH01 (WT32-ETH01) | FTDI/YP-05 adapter (3.3V)      | nema USB; TX→IO3, RX→IO1, GND→GND, IO0 na GND dok flešuješ              |
|                          |                                |                                                                         |

## Zajednički GND

Arduino GND, STM32 GND, ESP32 GND (i FTDI GND kad se koristi) — svi na
istu breadboard šinu.

## Signalne veze

Tačne veze (izvor istine za hardware):

| Od | Do | Svrha |
|---|---|---|
| **Arduino TX (pin 1, hardverski Serial)** | **STM32 PA10 (USART1 RX)** | poruke ka detektoru (115200 baud) |
| STM32 PA9 (USART1 TX) | Arduino RX (pin 0) | ACK ka Arduinu (opciono, trenutno se ne koristi) |
| **STM32 PA2 (USART2 TX)** | **ESP32 GPIO32 (pin CFG)** | eventi ka gateway-u (115200 baud) |
| STM32 PA3 (USART2 RX) | ESP32 TX (ako se koristi ACK) | ACK ka STM32 |
| **Arduino GND** | **STM32 GND** | zajednički GND (obavezno) |
| **STM32 GND** | **ESP32 GND** | zajednički GND (obavezno) |

Napomena: Arduino i ESP32 nemaju direktnu vezu — komuniciraju isključivo
preko STM32. Pin 1 odspojiti dok se uploaduje sketch.

Tačan raspored pinova na zaglavljima proveriti na štampi ploče / uputstvu
za STM32VLDISCOVERY.

## Napajanje

| Ploča | Odakle |
|---|---|
| Arduino Uno | svoj USB kabl |
| STM32 | svoj mini-USB kabl (ST-LINK) |
| ESP32-ETH01 | 5V pin ← 5V pin STM32 ploče (samo za probu) |

**Pravila:**
- Ne koristiti 3.3V sa STM32 za ESP32 (regulator slab, ESP32+Ethernet vuče
  ~200-300 mA, nije potvrđeno za konkretnu ploču)
- Ne spajati 3.3V pinove međusobno, ne gurati dva izvora na isti pin
- Zamena 5V i GND ubija ploču — proveriti polaritet pre uključivanja
- Ako se ESP32 resetuje pri podizanju Etherneta: kondenzator 220-470 µF
  preko 5V/GND, ili poseban 5V izvor
- FTDI VCC se ne spaja dok je ESP32 napajan sa STM32

## Ethernet

ESP32-ETH01 → Ethernet kabl → ruter.

## FTDI (programiranje/serijski monitor ESP32)

| FTDI | ESP32 |
|---|---|
| TX | IO3 |
| RX | IO1 |
| GND | GND |

FTDI na 3.3V. IO0 na GND samo tokom flešovanja, posle skinuti i resetovati.

## Nivo napona: Arduino (5V) → STM32 (3.3V) — NEREŠENO

Problem je samo linija Arduino TX → PA10 (obrnuti smer radi direktno).
Napajanje Uno sa 3.3V nije opcija (16 MHz traži ~4.5V+).

**Opcije (status: otvoreno, razdelnik odbačen u razgovoru):**
1. Razdelnik 1kΩ + 2kΩ — najsigurnije, trenutno NIJE izabrano
2. Direktna veza + serijski otpornik 1kΩ — SAMO ako je PA10 označen kao
   FT (5V tolerant) u datasheet-u STM32F100xB, tabela pinova, kolona I/O
   Level — nije potvrđeno
3. Level shifter modul
4. Napadač sa laptopa preko YP-05 (3.3V) umesto Arduina
5. Arduino Pro Mini 3.3V / 8MHz

**Akcija:** proveriti datasheet (opcija 2) pre sledećeg testa na breadboard-u.

## Pentest pristupne tačke

| Tačka | Kako se fizički pristupa | Šta testira |
|---|---|---|
| STM32→ESP32 linija (IO32) | FTDI/USB-serial direktno na IO32, STM32 TX isključen | Granicu poverenja ESP32 — da li prihvata podatke bez provere porekla |
| ESP32 HTTP server/Go API | sa bilo kog uređaja na istoj mreži | Robusnost na malformed/flood zahteve |