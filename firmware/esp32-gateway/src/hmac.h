/**
 * @file hmac.h
 * @brief HMAC-SHA256 (mbedtls) za ESP32 gateway — verifikacija STM32 event linija.
 *
 * MAC = HMAC-SHA256(kljuc, deo_linije_pre_"MAC=")[:4 bajta] -> 8 hex karaktera.
 * Ključ: firmware/esp32-gateway/secrets.h (NIKAD u git), identičan sa
 * firmware/stm32-detector/secrets.h i backend/.env (EIDS_HMAC_KEY).
 *
 * mbedTLS dolazi uz Arduino-ESP32 jezgro (`mbedtls/md.h`).
 */

#ifndef EIDS_ESP32_HMAC_H
#define EIDS_ESP32_HMAC_H

#include <stddef.h>
#include <stdint.h>

/** HMAC-SHA256(key, msg) -> 32 bajta. Vraća false ako mbedTLS zakaže. */
bool eidsHmacSha256(const char *key, const uint8_t *msg, size_t msgLen, uint8_t out[32]);

/** HMAC-SHA256 kao 64 hex karaktera + '\0' (velika slova). */
bool eidsHmacSha256Hex(const char *key, const char *msg, char outHex[65]);

/** Skraćeni UART MAC: HMAC[:4 bajta] kao 8 hex karaktera (velika slova). */
bool eidsMacTruncHex(const char *key, const char *msg, char outHex[9]);

/**
 * Provera potpisa: `signedPart` je deo linije pre ";MAC=" (npr.
 * "EVT=ACCEPT;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.4"), `macHex` je 8 hex
 * karaktera sa linije. Poređenje je constant-time.
 * Vraća true samo ako se MAC poklapa.
 */
bool eidsVerifyMac(const char *key, const char *signedPart, const char *macHex);

#endif /* EIDS_ESP32_HMAC_H */
