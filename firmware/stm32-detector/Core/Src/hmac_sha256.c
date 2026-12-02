/**
 * @file hmac_sha256.c
 * @brief HMAC-SHA256 (RFC 2104) i skraćeni UART MAC za E-IDS detektor.
 *
 * Ključ se prosleđuje pozivaocu (main.c ga uzima iz secrets.h) — u ovom
 * fajlu NEMA hardkodovanog ključa kako ne bi završio u git-u.
 *
 * Stек po pozivu: k[64] + ipad/opad[64]+[64] + 2 konteksta (~112 B svaki)
 * + inner[32]  ≈ 450 B, plus 256 B u transform-u ≈ 700 B ukupno. Bez malloc-a.
 */

#include "hmac_sha256.h"

#include <stdio.h>
#include <string.h>

void eids_hmac_sha256(const uint8_t *key, size_t key_len,
                      const uint8_t *msg, size_t msg_len,
                      uint8_t out[SHA256_DIGEST_LEN])
{
  uint8_t k[SHA256_BLOCK_LEN];
  uint8_t ipad[SHA256_BLOCK_LEN];
  uint8_t opad[SHA256_BLOCK_LEN];
  uint8_t inner[SHA256_DIGEST_LEN];
  sha256_ctx_t ctx;
  size_t i;

  memset(k, 0, sizeof(k));
  if (key_len > SHA256_BLOCK_LEN) {
    /* RFC 2104: ključ duži od bloka se prvo hešira. */
    eids_sha256(key, key_len, k);
  } else {
    memcpy(k, key, key_len);
  }

  for (i = 0; i < SHA256_BLOCK_LEN; i++) {
    ipad[i] = (uint8_t)(k[i] ^ 0x36);
    opad[i] = (uint8_t)(k[i] ^ 0x5c);
  }

  eids_sha256_init(&ctx);
  eids_sha256_update(&ctx, ipad, SHA256_BLOCK_LEN);
  eids_sha256_update(&ctx, msg, msg_len);
  eids_sha256_final(&ctx, inner);

  eids_sha256_init(&ctx);
  eids_sha256_update(&ctx, opad, SHA256_BLOCK_LEN);
  eids_sha256_update(&ctx, inner, SHA256_DIGEST_LEN);
  eids_sha256_final(&ctx, out);
}

void eids_hmac_sha256_hex(const char *key, const char *msg, char out_hex[65])
{
  static const char HEX[] = "0123456789ABCDEF";
  uint8_t digest[SHA256_DIGEST_LEN];
  size_t i;

  eids_hmac_sha256((const uint8_t *)key, strlen(key),
                   (const uint8_t *)msg, strlen(msg), digest);
  for (i = 0; i < SHA256_DIGEST_LEN; i++) {
    out_hex[i * 2]     = HEX[digest[i] >> 4];
    out_hex[i * 2 + 1] = HEX[digest[i] & 0x0F];
  }
  out_hex[64] = '\0';
}

void eids_mac_trunc_hex(const char *key, const char *msg, char out_hex[9])
{
  static const char HEX[] = "0123456789ABCDEF";
  uint8_t digest[SHA256_DIGEST_LEN];
  int i;

  eids_hmac_sha256((const uint8_t *)key, strlen(key),
                   (const uint8_t *)msg, strlen(msg), digest);

  /* Skraćujemo na PRVA 4 bajta (8 hex karaktera), velika slova. */
  for (i = 0; i < 4; i++) {
    out_hex[i * 2]     = HEX[digest[i] >> 4];
    out_hex[i * 2 + 1] = HEX[digest[i] & 0x0F];
  }
  out_hex[8] = '\0';
}
