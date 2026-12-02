# E-IDS - Project Biref

## Cilj
Embedded Intrusion Detection System: tri mirkokontrolera simuliarju lanac napadač -> detektor -> gateway, uz pentest ispitivanje granice poverenja između STM32 i ESP32, i dashboard za prikaz događaja.

## Ospeg
- Arduino Uno - simulacija napadača (validne, replay, izmenjene, malformed, flood, unknow-device poruke)
- STM32F100RBT6B - detekcija (CRC, SEQ/replay, rate limit, HMAC)
- ESP32-ETH01 - gateway prima UART, proverava HMAC, šalje dalje backend-u preko HTTP-a
- Go backend - prijem, skladištenje (SQLite), klasifikacija, REST + WebSocket API
- React frontend - live dashboard (log događaja, statistika)
- Pentest skrite - simulacija napada na HTTP/Mrežnom nivou (ESP32) i direktna injekcija na UART liniju STM32 - ESP32

## Zahtevi
- Detekcija - CRC-16/CCITT (Faza 1-3), replay preko SEQ, rate limiting, HMAC-SHA256 autentičnost (Faza 4).
- Granica poverenja STM32<-->ESP32 mora biti osigurana (HMAC + brojač)
- Dashboard mora prikazivati razliku između "odbačeno od STM32" i "odbačeno jer ESP32 ne veruje pošiljaocu" (AUTH reason)

## Rizici
- STM32F100 ima samo 8KB ram - HMAC-SHA256 implementacija mora biti pažljivo memorijski budžetirana
- ST-LINK/V1 nema virtuelni COM port -> debug STM32 strane ide samo preko LED-ova i UART2 eventa, otežava dijagnostiku

## Otovrena pitanja
1. Da li ESP32 radi HMAC proveru sam, ili samo prosleđuje raw+MAC Go backendu
   za finalnu proveru (trenutna odluka: oba, slojevito)
2. HTTP POST vs WebSocket za ESP32→Go (trenutna odluka: HTTP POST)
3. Ponašanje SEQ/replay brojača posle restarta bilo koje strane u lancu
