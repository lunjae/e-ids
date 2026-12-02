/**
 * @file sha256.h
 * @brief Minimalna SHA-256 implementacija za E-IDS (STM32F100xB, 8 KB RAM).
 *
 * Budžet memorije: kontekst je ~112 B (na heapu se ništa ne alocira),
 * transform koristi lokalni niz od 256 B (w[64]) — ukupno ispod 500 B
 * steka po pozivu. Nema dinamičkih alokacija.
 *
 * Ista API funkcija postoji i u firmware/esp32-gateway (mbedtls) i u
 * tools/crc16_hmac_ref.py — rezultati moraju biti bajt-po-bajt identični.
 */

#ifndef EIDS_SHA256_H
#define EIDS_SHA256_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SHA256_DIGEST_LEN 32
#define SHA256_BLOCK_LEN  64

typedef struct {
  uint32_t h[8];      /* 32 B */
  uint64_t total_len; /*  8 B */
  uint8_t  buf[64];   /* 64 B */
  uint32_t buf_len;   /*  4 B */
} sha256_ctx_t;

void eids_sha256_init(sha256_ctx_t *ctx);
void eids_sha256_update(sha256_ctx_t *ctx, const uint8_t *data, size_t len);
void eids_sha256_final(sha256_ctx_t *ctx, uint8_t digest[SHA256_DIGEST_LEN]);
void eids_sha256(const uint8_t *data, size_t len, uint8_t digest[SHA256_DIGEST_LEN]);

#ifdef __cplusplus
}
#endif

#endif /* EIDS_SHA256_H */
