/**
 * @file uart_link.cpp
 * @brief Parsiranje event linija + SEQ provera po ID-u (ESP32 gateway).
 */

#include "uart_link.h"

#include <stdlib.h>
#include <string.h>

/* ---------------- UartLineBuffer ---------------- */

UartLineBuffer::UartLineBuffer() : len_(0), ready_(false), dropped_(false)
{
  buf_[0] = '\0';
}

bool UartLineBuffer::push(char c)
{
  ready_ = false;

  if (c == '\n') {
    if (dropped_) {
      /* predugačka linija (>= UART_LINE_MAX bez '\n'): nikad se ne obrađuje */
      dropped_ = false;
      len_ = 0;
      ready_ = false;
      return false;
    }
    if (len_ > 0) {
      buf_[len_] = '\0';
      ready_ = true;
    } else {
      ready_ = false;
    }
    len_ = 0;
    return ready_;
  }
  if (c == '\r') {
    return false;
  }
  if (dropped_) {
    return false;         // već odbačena, čekamo novi '\n'
  }
  if (len_ >= UART_LINE_MAX) {
    dropped_ = true;      // test-plan: bafer se ne prelama, linija se odbacuje
    len_ = 0;
    return false;
  }
  buf_[len_++] = c;
  return false;
}

/* ---------------- parsiranje ---------------- */

/**
 * Pronalazi "NAME=value" u liniji (i na početku i posle ';').
 * @param stopSemicolon true  -> vrednost seče na ';' (EVT, REASON, MAC, ID, SEQ...)
 *                      false -> vrednost ide do kraja ili do ";MAC=" (MSG)
 * @return pokazivač na vrednost u `line` (nullptr = polje ne postoji).
 */
static const char *find_field_span(const char *line, const char *name,
                                   bool stopSemicolon)
{
  size_t nlen = strlen(name);
  if (strncmp(line, name, nlen) == 0 && line[nlen] == '=') {
    return line + nlen + 1;
  }
  char needle[24];
  if (nlen + 2 >= sizeof(needle)) {
    return nullptr;
  }
  needle[0] = ';';
  memcpy(needle + 1, name, nlen);
  needle[nlen + 1] = '=';
  needle[nlen + 2] = '\0';

  const char *hit = strstr(line, needle);
  if (hit == nullptr) {
    return nullptr;
  }
  (void)stopSemicolon;
  return hit + 1 + nlen + 1;
}

/** Kopira vrednost polja u out (max cap-1 znakova), vraća true ako postoji. */
static bool find_field(const char *line, const char *name, char *out, size_t cap,
                       bool stopSemicolon = true)
{
  const char *val = find_field_span(line, name, stopSemicolon);
  if (val == nullptr || cap == 0) {
    return false;
  }
  size_t i = 0;
  while (val[i] != '\0') {
    if (stopSemicolon && val[i] == ';') {
      break;
    }
    if (!stopSemicolon && i + 5 < cap &&
        val[i] == ';' && strncmp(val + i, ";MAC=", 5) == 0) {
      break;                    // MSG traje do ;MAC= polja
    }
    if (i + 1 >= cap) {
      break;
    }
    out[i] = val[i];
    i++;
  }
  out[i] = '\0';
  return true;
}

bool uart_parse_event(const char *line, ParsedEvent &out)
{
  memset(&out, 0, sizeof(out));
  if (line == nullptr || strncmp(line, "EVT=", 4) != 0) {
    return false;
  }
  out.valid = true;

  char scratch[UART_LINE_MAX + 1];

  if (!find_field(line, "EVT", out.evt, sizeof(out.evt))) {
    out.valid = false;
    return false;
  }

  if (find_field(line, "REASON", out.reason, sizeof(out.reason))) {
    out.hasReason = true;
  }
  if (find_field(line, "MAC", out.mac, sizeof(out.mac))) {
    out.hasMac = true;
  }
  if (find_field(line, "MSG", out.msg, sizeof(out.msg), /*stopSemicolon=*/false)) {
    out.hasMsg = true;

    if (find_field(out.msg, "ID", out.id, sizeof(out.id))) {
      out.hasId = true;
    }
    if (find_field(out.msg, "SEQ", scratch, sizeof(scratch))) {
      out.hasSeq = true;
      out.seq = strtoul(scratch, nullptr, 10);
    }
    if (find_field(out.msg, "TYPE", out.type, sizeof(out.type))) {
      out.hasType = true;
    }
    if (find_field(out.msg, "VALUE", scratch, sizeof(scratch))) {
      out.hasValue = true;
      out.value = strtof(scratch, nullptr);
    }
  }
  return true;
}

/* ---------------- SEQ po ID-u ---------------- */

size_t uart_signed_part(const char *line, char *signedOut, size_t cap, char macOut[9])
{
  if (line == nullptr || signedOut == nullptr || cap == 0) {
    return 0;
  }
  const char *p = strstr(line, ";MAC=");
  if (p == nullptr) {
    return 0;
  }
  size_t n = (size_t)(p - line);
  if (n >= cap) {
    return 0;               // predugačak deo za bafer — tretiraj kao nepostojeći MAC
  }
  memcpy(signedOut, line, n);
  signedOut[n] = '\0';

  const char *m = p + 5;
  size_t i = 0;
  while (i < 8 && m[i] != '\0' && m[i] != ';' && m[i] != ' ' && m[i] != '\r' && m[i] != '\n') {
    macOut[i] = m[i];
    i++;
  }
  macOut[i] = '\0';
  return n;
}


#define SEQ_SLOTS 8

struct SeqSlot {
  char id[8];
  uint32_t seq;
  bool known;
};

static SeqSlot seq_slots[SEQ_SLOTS];

bool uart_seq_check_accept(ParsedEvent &ev)
{
  if (!ev.hasId || !ev.hasSeq) {
    /* STM32 je izvor istine za ID/SEQ; bez polja ne možemo voditi brojač —
       tretiraj kao da nije replay (MAC je već prošao). */
    return true;
  }

  SeqSlot *slot = nullptr;
  SeqSlot *freeSlot = nullptr;
  for (int i = 0; i < SEQ_SLOTS; i++) {
    if (seq_slots[i].known && strcmp(seq_slots[i].id, ev.id) == 0) {
      slot = &seq_slots[i];
      break;
    }
    if (!seq_slots[i].known && freeSlot == nullptr) {
      freeSlot = &seq_slots[i];
    }
  }
  if (slot == nullptr) {
    slot = (freeSlot != nullptr) ? freeSlot : &seq_slots[0];
    strncpy(slot->id, ev.id, sizeof(slot->id) - 1);
    slot->id[sizeof(slot->id) - 1] = '\0';
    slot->known = false;              // prvi validan MAC posle restarta prihvata se
  }

  if (slot->known && ev.seq <= slot->seq) {
    return false;                     // replay -> reason=replay (NE auth)
  }
  slot->seq = ev.seq;
  slot->known = true;
  return true;
}

void uart_seq_reset(void)
{
  memset(seq_slots, 0, sizeof(seq_slots));
}

/* ---------------- enumi ---------------- */

const char *uart_reason_lower(const char *reason)
{
  if (reason == nullptr) {
    return nullptr;
  }
  if (strcmp(reason, "CRC") == 0)          return "crc";
  if (strcmp(reason, "MALFORMED") == 0)    return "malformed";
  if (strcmp(reason, "REPLAY") == 0)       return "replay";
  if (strcmp(reason, "UNKNOWN_ID") == 0)   return "unknown_id";
  if (strcmp(reason, "RATE_LIMIT") == 0)   return "rate_limit";
  if (strcmp(reason, "ID") == 0)           return "unknown_id";   // legacy naziv iz main.c
  if (strcmp(reason, "FLOODING") == 0)     return "rate_limit";   // legacy naziv iz main.c
  if (strcmp(reason, "AUTH") == 0)         return "auth";
  return nullptr;                          // nepoznat enum -> backend ce odbaciti
}
