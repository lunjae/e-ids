/**
 * @file hmac.cpp
 * @brief HMAC-SHA256 preko mbedTLS (`mbedtls/md.h`) za ESP32 gateway.
 *
 * Referentna implementacija: tools/crc16_hmac_ref.py (iste vrednosti).
 */

#include "hmac.h"

#include <string.h>

#include <mbedtls/md.h>

static const char HEX_UPPER[] = "0123456789ABCDEF";

bool eidsHmacSha256(const char *key, const uint8_t *msg, size_t msgLen, uint8_t out[32])
{
  if (key == nullptr || msg == nullptr || out == nullptr) {
    return false;
  }
  const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (info == nullptr) {
    return false;
  }
  const int rc = mbedtls_md_hmac(info,
                                 reinterpret_cast<const unsigned char *>(key), strlen(key),
                                 msg, msgLen,
                                 out);
  return rc == 0;
}

bool eidsHmacSha256Hex(const char *key, const char *msg, char outHex[65])
{
  uint8_t digest[32];
  if (msg == nullptr || !eidsHmacSha256(key, reinterpret_cast<const uint8_t *>(msg),
                                        strlen(msg), digest)) {
    return false;
  }
  for (int i = 0; i < 32; i++) {
    outHex[i * 2]     = HEX_UPPER[digest[i] >> 4];
    outHex[i * 2 + 1] = HEX_UPPER[digest[i] & 0x0F];
  }
  outHex[64] = '\0';
  return true;
}

bool eidsMacTruncHex(const char *key, const char *msg, char outHex[9])
{
  uint8_t digest[32];
  if (msg == nullptr || !eidsHmacSha256(key, reinterpret_cast<const uint8_t *>(msg),
                                        strlen(msg), digest)) {
    return false;
  }
  for (int i = 0; i < 4; i++) {          // PRVA 4 bajta -> 8 hex karaktera
    outHex[i * 2]     = HEX_UPPER[digest[i] >> 4];
    outHex[i * 2 + 1] = HEX_UPPER[digest[i] & 0x0F];
  }
  outHex[8] = '\0';
  return true;
}

bool eidsVerifyMac(const char *key, const char *signedPart, const char *macHex)
{
  char expected[9];
  if (signedPart == nullptr || macHex == nullptr || strlen(macHex) != 8) {
    return false;
  }
  if (!eidsMacTruncHex(key, signedPart, expected)) {
    return false;
  }
  // Poređenje nezavisno od veličine slova (kao i Go backend: hmac.Equal nakon
  // hex.DecodeString) — STM32 šalje velika slova, ali format je hex.
  unsigned char diff = 0;
  for (int i = 0; i < 8; i++) {
    unsigned char a = (unsigned char)expected[i];
    unsigned char b = (unsigned char)macHex[i];
    if (b >= 'a' && b <= 'f') {
      b = (unsigned char)(b - 32);
    }
    diff = (unsigned char)(diff | (a ^ b));
  }
  return diff == 0;                       // constant-time upoređivanje
}
