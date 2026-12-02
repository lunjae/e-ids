/**
 * @file backend_client.cpp
 * @brief JSON POST preko HTTPClient (Arduino-ESP32) ka Go backendu.
 *
 * Ne koristi ArduinoJson — gradimo JSON ručno sa snprintf-om (kontrolisano,
 * bez heap fragmetacije). Veliki baferi su staticki, ne na steku.
 */

#include "backend_client.h"

#include <stdio.h>
#include <string.h>

#include <Arduino.h>   // Serial — dijagnostika HTTP grešaka
#include <HTTPClient.h>
#include <WiFiClient.h>        // plain http://
#include <WiFiClientSecure.h>  // https:// (tunnel); ako core 3.x ne nađe → <NetworkClientSecure.h>

#include "secrets.h"   // BACKEND_EVENTS_URL, BACKEND_HEARTBEAT_URL, BACKEND_AUTH_TOKEN

static uint32_t eventCounter = 0;

void backend_next_event_id(char out[16])
{
  eventCounter++;
  snprintf(out, 16, "evt_%06lu", (unsigned long)eventCounter);
}

/* Escape za JSON string vrednosti (minimalan: \ " i kontrolni znakovi). */
static void json_escape(const char *in, char *out, size_t cap)
{
  size_t o = 0;
  for (size_t i = 0; in != nullptr && in[i] != '\0' && o + 2 < cap; i++) {
    const unsigned char c = (unsigned char)in[i];
    if (c == '"' || c == '\\') {
      if (o + 3 >= cap) break;
      out[o++] = '\\';
      out[o++] = (char)c;
    } else if (c < 0x20) {
      if (o + 7 >= cap) break;
      o += snprintf(out + o, cap - o, "\\u%04x", c);
    } else {
      out[o++] = (char)c;
    }
  }
  out[o] = '\0';
}

static bool post_json(const char *url, const char *json, uint16_t *httpCodeOut)
{
  if (url == nullptr || url[0] == '\0') {
    return false;
  }
  // Prefiks URL-a bira klijent: https:// → WiFiClientSecure (tunnel nema CA
  // u firmwareu → setInsecure), http:// → običan WiFiClient. Oba klijenta su
  // u istoj funkciji i žive do kraja http.end() (deklarisani PRE HTTPClient:
  // destruktoria se pozivaju obrnuto → http se razara prvi).
  const bool secure = (strncmp(url, "https://", 8) == 0);
  WiFiClientSecure sclient;
  WiFiClient       pclient;
  HTTPClient       http;

  http.setTimeout(8000);   // TLS + javni internet (ranije 3000)
  http.setReuse(false);
  if (secure) {
    sclient.setInsecure();   // bez provere sertifikata (demo tunel)
    if (!http.begin(sclient, url)) {
      return false;
    }
  } else {
    if (!http.begin(pclient, url)) {
      return false;
    }
  }
  http.addHeader("Content-Type", "application/json");
  // Runtime provera (ne #if): string literal se ne može dereferencirati u
  // preprocessor izrazu; prazan token jednostavno preskače header.
  if (BACKEND_AUTH_TOKEN[0] != '\0') {
    http.addHeader("X-EIDS-Token", BACKEND_AUTH_TOKEN);
  }

  const int code = http.POST(reinterpret_cast<uint8_t *>(const_cast<char *>(json)),
                             strlen(json));
  if (httpCodeOut != nullptr) {
    *httpCodeOut = (uint16_t)code;
  }
  if (code < 0) {
    // Korak 0: tačan uzrok neuspeha (connection refused, DNS, send header failed...)
    Serial.printf("[HTTP] POST %s -> %d (%s)\n", url, code,
                  HTTPClient::errorToString(code).c_str());
  } else if (code < 200 || code > 299) {
    Serial.printf("[HTTP] POST %s -> %d\n", url, code);
  }
  http.end();
  return code >= 200 && code < 300;
}

bool backend_post_event(const ParsedEvent &ev, const char *rawLine,
                        EventStatus status, const char *reason, bool macValid,
                        uint32_t uptimeMs)
{
  static char lineEsc[2 * UART_LINE_MAX + 8];
  static char body[1024];
  char eventId[16];

  backend_next_event_id(eventId);
  json_escape(rawLine != nullptr ? rawLine : "", lineEsc, sizeof(lineEsc));

  const char *msgId = ev.hasId ? ev.id : nullptr;
  const char *msgType = ev.hasType ? ev.type : nullptr;
  char msgBuf[160];
  msgBuf[0] = '\0';
  if (ev.hasMsg) {
    /* message objekat: {"id":"01","seq":15,"type":"DATA","value":25.4} */
    int n = snprintf(msgBuf, sizeof(msgBuf), "{");
    if (ev.hasId) {
      n += snprintf(msgBuf + n, sizeof(msgBuf) - n, "\"id\":\"%s\",", msgId);
    }
    if (ev.hasSeq) {
      n += snprintf(msgBuf + n, sizeof(msgBuf) - n, "\"seq\":%lu,",
                    (unsigned long)ev.seq);
    }
    if (ev.hasType) {
      n += snprintf(msgBuf + n, sizeof(msgBuf) - n, "\"type\":\"%s\",", msgType);
    }
    if (ev.hasValue) {
      n += snprintf(msgBuf + n, sizeof(msgBuf) - n, "\"value\":%.2f", (double)ev.value);
    }
    /* ukloni eventualni završni zarez */
    size_t len = strlen(msgBuf);
    while (len > 1 && msgBuf[len - 1] == ',') {
      msgBuf[--len] = '\0';
    }
    snprintf(msgBuf + len, sizeof(msgBuf) - len, "}");
  } else {
    snprintf(msgBuf, sizeof(msgBuf), "null");
  }

  const int n = snprintf(body, sizeof(body),
    "{"
    "\"schema_version\":1,"
    "\"event_id\":\"%s\","
    "\"device_uptime_ms\":%lu,"
    "\"source\":\"stm32\","
    "\"status\":\"%s\","
    "\"reason\":%s%s%s,"
    "\"mac_valid\":%s,"
    "\"message\":%s,"
    "\"raw_line\":\"%s\""
    "}",
    eventId,
    (unsigned long)uptimeMs,
    status == EventStatus::Accept ? "accept" : "reject",
    (reason != nullptr) ? "\"" : "",
    (reason != nullptr) ? reason : "null",
    (reason != nullptr) ? "\"" : "",
    macValid ? "true" : "false",
    msgBuf,
    lineEsc);

  if (n <= 0 || (size_t)n >= sizeof(body)) {
    return false;   // nikad ne šaljemo nepotpun JSON
  }

  uint16_t code = 0;
  return post_json(BACKEND_EVENTS_URL, body, &code);
}

bool backend_post_heartbeat(uint32_t uptimeS, const char *ip, uint32_t freeHeap)
{
  static char body[256];
  const int n = snprintf(body, sizeof(body),
    "{\"schema_version\":1,\"uptime_s\":%lu,\"ip\":\"%s\",\"free_heap\":%lu}",
    (unsigned long)uptimeS,
    (ip != nullptr) ? ip : "0.0.0.0",
    (unsigned long)freeHeap);
  if (n <= 0 || (size_t)n >= sizeof(body)) {
    return false;
  }
  uint16_t code = 0;
  return post_json(BACKEND_HEARTBEAT_URL, body, &code);
}
