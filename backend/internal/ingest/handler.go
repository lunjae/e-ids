// Package ingest prima Event JSON od ESP32 gateway-a (docs/api.md §1),
// radi NEZAVISNU drugu HMAC proveru (slojevito poverenje — vidi
// docs/PROJECT.md §Otvorena pitanja 1: "trenutna odluka: oba, slojevito"),
// upisuje u SQLite i šalje WebSocket broadcast.
package ingest

import (
	"context"
	"crypto/hmac"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"log"
	"net/http"
	"strings"

	"github.com/canandi/e-ids/backend/internal/classify"
	"github.com/canandi/e-ids/backend/internal/store"
)

// Broadcaster je WebSocket hub (vidi internal/api). Interfejs sprečava
// kružno pakovanje ingest <-> api.
type Broadcaster interface {
	Broadcast(payload []byte)
}

// StoreAPI je ono što Handler traži od store.Store (radi testabilnosti).
type StoreAPI interface {
	InsertEvent(ctx context.Context, ev *store.Event) (string, error)
	InsertHeartbeat(ctx context.Context, uptimeS uint64, ip string, freeHeap uint64) error
}

// Handler za POST /api/events i POST /api/heartbeat.
type Handler struct {
	store StoreAPI
	hub   Broadcaster

	// hmacKey je deljeni ključ sa STM32/ESP32 (EIDS_HMAC_KEY). Prazno =
	// druga provera isključena (važi samo ono što gateway prijavi).
	hmacKey string

	// requireMAC: true = linija bez ";MAC=" polja automatski reason=auth.
	requireMAC bool
}

// NewHandler kreira handler drugog sloja provere.
func NewHandler(st StoreAPI, hub Broadcaster, hmacKey string, requireMAC bool) *Handler {
	return &Handler{store: st, hub: hub, hmacKey: hmacKey, requireMAC: requireMAC}
}

// eventPayload je ulazni JSON tačno po docs/api.md §1.
type eventPayload struct {
	SchemaVersion  int            `json:"schema_version"`
	EventID        string         `json:"event_id"`
	DeviceUptimeMs uint64         `json:"device_uptime_ms"`
	Source         string         `json:"source"`
	Status         string         `json:"status"`
	Reason         *string        `json:"reason"`
	MacValid       *bool          `json:"mac_valid"`
	Message        *store.Message `json:"message"`
	RawLine        string         `json:"raw_line"`
}

// heartbeatPayload je docs/api.md §2.
type heartbeatPayload struct {
	SchemaVersion int    `json:"schema_version"`
	UptimeS       uint64 `json:"uptime_s"`
	IP            string `json:"ip"`
	FreeHeap      uint64 `json:"free_heap"`
}

// Events je handler za POST /api/events.
func (h *Handler) Events(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeJSON(w, http.StatusMethodNotAllowed, map[string]any{"error": "method not allowed"})
		return
	}
	r.Body = http.MaxBytesReader(w, r.Body, 64*1024)

	// Go json dekoder preskače nepoznata polja — api.md: "nepoznata polja
	// u JSON-u se ignorišu, ne izazivaju grešku parsiranja".
	var p eventPayload
	if err := json.NewDecoder(r.Body).Decode(&p); err != nil {
		if !errors.Is(err, io.EOF) {
			writeJSON(w, http.StatusBadRequest, map[string]any{"error": "bad json: " + err.Error()})
			return
		}
		writeJSON(w, http.StatusBadRequest, map[string]any{"error": "empty body"})
		return
	}

	if p.RawLine == "" {
		writeJSON(w, http.StatusBadRequest, map[string]any{"error": "raw_line required"})
		return
	}
	if p.Status == "" {
		writeJSON(w, http.StatusBadRequest, map[string]any{"error": "status required"})
		return
	}

	ev := &store.Event{
		SchemaVersion:  p.SchemaVersion,
		EventID:        p.EventID,
		DeviceUptimeMs: p.DeviceUptimeMs,
		Source:         p.Source,
		Status:         strings.ToLower(p.Status),
		Reason:         p.Reason,
		MacValid:       p.MacValid != nil && *p.MacValid,
		Message:        p.Message,
		RawLine:        p.RawLine,
	}

	// ---- NEZAVISNA druga HMAC provera (slojevito poverenje) ----
	h.applyIndependentMacCheck(ev)

	if err := classify.Normalize(ev); err != nil {
		writeJSON(w, http.StatusBadRequest, map[string]any{"error": err.Error()})
		return
	}

	receivedAt, err := h.store.InsertEvent(r.Context(), ev)
	if err != nil {
		log.Printf("ingest: insert event %s: %v", ev.EventID, err)
		writeJSON(w, http.StatusInternalServerError, map[string]any{"error": "storage error"})
		return
	}
	ev.ReceivedAt = receivedAt

	// WebSocket broadcast: {"type":"event","data":{...Event...}}
	if h.hub != nil {
		if payload, err := json.Marshal(struct {
			Type string       `json:"type"`
			Data *store.Event `json:"data"`
		}{Type: "event", Data: ev}); err == nil {
			h.hub.Broadcast(payload)
		}
	}

	writeJSON(w, http.StatusOK, map[string]any{
		"received":    true,
		"received_at": receivedAt,
	})
}

// Heartbeat je handler za POST /api/heartbeat (docs/api.md §2).
func (h *Handler) Heartbeat(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeJSON(w, http.StatusMethodNotAllowed, map[string]any{"error": "method not allowed"})
		return
	}
	r.Body = http.MaxBytesReader(w, r.Body, 16*1024)

	var p heartbeatPayload
	if err := json.NewDecoder(r.Body).Decode(&p); err != nil {
		writeJSON(w, http.StatusBadRequest, map[string]any{"error": "bad json"})
		return
	}
	if err := h.store.InsertHeartbeat(r.Context(), p.UptimeS, p.IP, p.FreeHeap); err != nil {
		log.Printf("ingest: heartbeat: %v", err)
		writeJSON(w, http.StatusInternalServerError, map[string]any{"error": "storage error"})
		return
	}
	writeJSON(w, http.StatusOK, map[string]any{"received": true})
}

// applyIndependentMacCheck ponovo računa MAC nad raw_line-om.
//
// Pravila:
//   - potpisuje se deo linije pre ";MAC=" (docs/protocol.md §3)
//   - MAC ne validan -> mac_valid=false; ako je status bio "accept",
//     prebacuje se u "reject" + reason="auth" (odvojen brojač spoofed)
//   - linija bez ";MAC=" polja -> po requireMAC (podrazumevano true)
//     ide u reason=auth, kako tvrdi docs/test-plan.md §2
//   - backend NIKAD ne prebacuje reject u accept — odluka gateway-a
//     (replay/rate limit) stoji; backend samo može dodatno da odbaci
func (h *Handler) applyIndependentMacCheck(ev *store.Event) {
	if h.hmacKey == "" {
		log.Printf("ingest: EIDS_HMAC_KEY nije podešen — druga HMAC provera preskočena")
		return
	}

	idx := strings.Index(ev.RawLine, ";MAC=")
	if idx < 0 {
		ev.MacValid = false
		if h.requireMAC && ev.Status == classify.StatusAccept {
			ev.Status = classify.StatusReject
			r := classify.ReasonAuth
			ev.Reason = &r
		}
		return
	}

	signed := ev.RawLine[:idx]
	mac := ev.RawLine[idx+len(";MAC="):]
	if i := strings.IndexAny(mac, "; \t\r\n"); i >= 0 {
		mac = mac[:i] // zaštita od naknadno zakačenih polja
	}

	if !macMatches(h.hmacKey, signed, mac) {
		ev.MacValid = false
		if ev.Status == classify.StatusAccept {
			ev.Status = classify.StatusReject
			r := classify.ReasonAuth
			ev.Reason = &r
		}
		return
	}
	ev.MacValid = true
}

// macMatches računa HMAC-SHA256(key, signed)[:4 bajta] i upoređuje sa mac
// (8 hex karaktera, poređenje nezavisno od veličine slova).
func macMatches(key, signed, mac string) bool {
	if len(mac) != 8 {
		return false
	}
	macBytes, err := hex.DecodeString(mac)
	if err != nil || len(macBytes) != 4 {
		return false
	}
	digest := hmac.New(sha256.New, []byte(key))
	digest.Write([]byte(signed))
	return hmac.Equal(digest.Sum(nil)[:4], macBytes)
}

func writeJSON(w http.ResponseWriter, code int, v any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.WriteHeader(code)
	_ = json.NewEncoder(w).Encode(v)
}
