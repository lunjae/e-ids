/**
 * @file secrets.example.h
 *
 * TEMPLATE — kopiraj u secrets.h i promeni ključ:
 *     cp Core/Inc/secrets.example.h Core/Inc/secrets.h
 *
 * secrets.h je u .git/info/exclude i (nakon potvrde) u .gitignore —
 * NIKAD ne ide u git. Ključ mora biti bajt-po-bajt identičan na:
 *   - firmware/stm32-detector/Core/Inc/secrets.h (STM32, potpisuje event linije)
 *   - firmware/esp32-gateway/secrets.h       (ESP32, verifikuje ih)
 *   - backend/.env (EIDS_HMAC_KEY)           (Go, nezavisna druga provera)
 *
 * Laboratorijski ključ iz postojećeg main.c (privremeno, dok se ne potvrdi
 * prelazak na secrets.h): "EIDS-HMAC-KEY-2026"
 */

#ifndef EIDS_SECRETS_H
#define EIDS_SECRETS_H

#define HMAC_KEY "<ZAMENI-ME-ISTIM-KLJUCEM-NA-SVE-TRI-STRANE>"

#endif /* EIDS_SECRETS_H */
