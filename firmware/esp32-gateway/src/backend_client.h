/**
 * @file backend_client.h
 * @brief HTTP POST Event/Heartbeat JSON-a ka Go backendu (docs/api.md §1-2).
 *
 * Svi parametri mreže i adresa backend-a dolaze iz secrets.h (NE u git):
 *   BACKEND_EVENTS_URL  npr. "http://192.168.0.10:8080/api/events"
 *   BACKEND_HEARTBEAT_URL .../api/heartbeat
 *   BACKEND_AUTH_TOKEN   opciono (X-EIDS-Token), prazno = bez tokena
 */

#ifndef EIDS_ESP32_BACKEND_CLIENT_H
#define EIDS_ESP32_BACKEND_CLIENT_H

#include <stdint.h>

#include "uart_link.h"

/** Event status (api.md enum "accept" | "reject"). */
enum class EventStatus { Accept, Reject };

/**
 * Postavlja ParsedEvent kao Event JSON (docs/api.md §1) i šalje POST.
 * @param ev        parsiran UART event
 * @param rawLine   originalna UART linija (uvek se čuva radi debagovanja)
 * @param status    "accept"/"reject" — odluka gateway-a (posle MAC+SEQ provere)
 * @param reason    mala slova ("crc", "replay", "auth", ...) ili nullptr
 * @param macValid  rezultat MAC provere na ESP32 strani
 * @param uptimeMs  millis()
 * @return HTTP 2xx -> true
 */
bool backend_post_event(const ParsedEvent &ev, const char *rawLine,
                        EventStatus status, const char *reason, bool macValid,
                        uint32_t uptimeMs);

/** POST /api/heartbeat (docs/api.md §2). */
bool backend_post_heartbeat(uint32_t uptimeS, const char *ip, uint32_t freeHeap);

/** Svež event_id polje ("evt_000123") za sledeći događaj. */
void backend_next_event_id(char out[16]);

#endif /* EIDS_ESP32_BACKEND_CLIENT_H */
