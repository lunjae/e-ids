/**
 * @file hmac_sha256.h
 * @brief HMAC-SHA256 + skraćeni (truncated) MAC za E-IDS UART event linije.
 *
 * MAC format (vidi docs/protocol.md §3):
 *   MAC = HMAC-SHA256(kljuc, deo_linije_pre_"MAC=")[:4 bajta] -> 8 hex karaktera,
 *   velika slova, bez prefiksa "0x".
 *
 * Primer: "EVT=ACCEPT;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.4;MAC=FE0D3208"
 *          \__ potpisuje se sve do ";MAC=" (uključujući "EVT=..." i "MSG=...")
 *
 * Ključ nikad ne ide u git — drži se u firmware/stm32-detector/secrets.h
 * (vidi secrets.example.h).
 */

#ifndef EIDS_HMAC_SHA256_H
#define EIDS_HMAC_SHA256_H

#include <stddef.h>
#include <stdint.h>

#include "sha256.h"

#ifdef __cplusplus
extern "C" {
#endif

/** HMAC-SHA256(key, msg) -> 32 bajta. */
void eids_hmac_sha256(const uint8_t *key, size_t key_len,
                       const uint8_t *msg, size_t msg_len,
                       uint8_t out[SHA256_DIGEST_LEN]);

/**
 * HMAC-SHA256 kao hex string (65 bajtova, uključujući '\0').
 * Koristi se za dijagnostiku/reference, ne na hot putanji.
 */
void eids_hmac_sha256_hex(const char *key, const char *msg, char out_hex[65]);

/**
 * Skraćeni MAC za UART: HMAC-SHA256(key, msg)[:4 bajta] kao 8 hex karaktera.
 * @param out_hex mora imati bar 9 bajtova (8 znakova + '\0').
 */
void eids_mac_trunc_hex(const char *key, const char *msg, char out_hex[9]);

#ifdef __cplusplus
}
#endif

#endif /* EIDS_HMAC_SHA256_H */
