/**
 * @file uart_link.h
 * @brief Parsiranje UART event linija (STM32 -> ESP32) i SEQ provera po ID-u.
 *
 * Format (docs/protocol.md §2-3):
 *   EVT=ACCEPT;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.4;MAC=FE0D3208
 *   EVT=REJECT;REASON=CRC;MSG=ID=01;SEQ=15;TYPE=DATA;VALUE=25.1;MAC=A025D63A
 *   EVT=REJECT;REASON=MALFORMED;MAC=XXXXXXXX
 *
 * Redosled provera na gateway-u (docs/test-plan.md §2):
 *   1) MAC  -> ne prođe: reason=auth, brojač "spoofed" (odvojen od rejected)
 *   2) SEQ po ID-u (mora rasti; posle restarta prihvata prvi validan MAC)
 *   3) tek onda event ide dalje ka backend-u
 */

#ifndef EIDS_ESP32_UART_LINK_H
#define EIDS_ESP32_UART_LINK_H

#include <stddef.h>
#include <stdint.h>

#define LINK_RX_PIN 5  
#define UART_LINE_MAX 200   // docs/test-plan.md: linija bez \n duža od 200 se odbacuje

/** Parsirani event sa UART linije. */
struct ParsedEvent {
  bool valid;                 // linija ima ispravan "EVT=" prefiks
  char evt[12];               // "ACCEPT" | "REJECT"
  bool hasReason;
  char reason[16];            // CRC | MALFORMED | REPLAY | UNKNOWN_ID | RATE_LIMIT | ID | FLOODING ...
  bool hasMsg;
  char msg[96];               // deo iza "MSG=" (ID=...;VALUE=...)
  bool hasMac;
  char mac[9];                // 8 hex + '\0'

  // izvučeno iz MSG polja (best-effort; validnost proverava STM32)
  bool hasId;
  char id[8];
  bool hasSeq;
  uint32_t seq;
  bool hasType;
  char type[16];
  
  bool hasValue;
  float value;
};

/**
 * Akumulator linija: hrani bajt po bajt, vraća gotovu liniju bez '\n'/'\r'.
 * Linija duža od UART_LINE_MAX se nikad ne isporučuje (preliva se odbacuje).
 */
class UartLineBuffer {
 public:
  UartLineBuffer();

  /**
   * Ubacuje jedan bajt.
   * @return true ako je linija kompletna (onda je `line()` validan string
   *         do narednog push() poziva), inače false.
   */
  bool push(char c);

  /** Poslednja kompletna linija (bez terminatora). */
  const char *line() const { return buf_; }

  /** True ako je poslednja linija bila predugačka i odbačena. */
  bool lastDroppedTooLong() const { return dropped_; }

 private:
  char buf_[UART_LINE_MAX + 1];
  size_t len_;
  bool ready_;
  bool dropped_;
};

/** Parsira kompletnu liniju u `out`. Vraća false ako linija nije event. */
bool uart_parse_event(const char *line, ParsedEvent &out);

/**
 * Iseca liniju na deo koji se potpisuje (sve pre ";MAC=") i na MAC.
 * Ako linija nema ";MAC=" polje, vraća 0 (potpisivanje/verifikacija nemaju šta).
 * @param signedOut bar cap bajtova; @param macOut bar 9 bajtova.
 * @return dužina signed dela (0 = nema MAC polja).
 */
size_t uart_signed_part(const char *line, char *signedOut, size_t cap, char macOut[9]);

/**
 * SEQ provera PO ID-u: mora rasti. Posle restarta (seqKnown=false) prihvata
 * se prvi red — tek nakon što je MAC validan (pozvati isključivo posle MAC
 * provere). Ako prođe, pamti novi SEQ.
 * @return true = prošlo (nije replay), false = replay -> reason=replay.
 */
bool uart_seq_check_accept(ParsedEvent &ev);

/** Zaboravlja sve SEQ stanje (npr. test "restart gateway-a"). */
void uart_seq_reset(void);

/** ASCII enumi -> mala slova za api.md ("CRC" -> "crc", ...). */
const char *uart_reason_lower(const char *reason);

#endif /* EIDS_ESP32_UART_LINK_H */
