// Package classify normalizuje i validira Event polja (enumi su fiksni u
// docs/api.md) i izvodi "sloj zaštite" (layer) — koja provera je odbacila
// poruku. Koristi ga ingest pre upisa u SQLite.
package classify

import (
	"strings"

	"github.com/canandi/e-ids/backend/internal/store"
)

// Enum vrednosti iz docs/api.md (NE izmišljati nove bez ažuriranja api.md).
const (
	StatusAccept = "accept"
	StatusReject = "reject"

	ReasonCRC       = "crc"
	ReasonMalformed = "malformed"
	ReasonReplay    = "replay"
	ReasonUnknownID = "unknown_id"
	ReasonRateLimit = "rate_limit"
	ReasonAuth      = "auth"
)

// validReasons je zatvoren skup — sve ostalo je greška parsiranja.
var validReasons = map[string]bool{
	ReasonCRC:       true,
	ReasonMalformed: true,
	ReasonReplay:    true,
	ReasonUnknownID: true,
	ReasonRateLimit: true,
	ReasonAuth:      true,
}

// ValidStatus proverava status enum.
func ValidStatus(s string) bool { return s == StatusAccept || s == StatusReject }

// ValidReason proverava reason enum (pazan string "": znači reason: null).
func ValidReason(r string) bool { return r == "" || validReasons[r] }

// Layer vraća sloj zaštite koji je izazvao odbijanje (docs/test-plan.md §4).
//
//	auth        -> granica poverenja STM32<->ESP32 (HMAC na gateway-u/backu)
//	integrity   -> CRC-16/CCITT (Arduino -> STM32)
//	sequence    -> SEQ/replay brojač
//	identity    -> nepoznat ID uređaja
//	rate        -> rate limiting (flood)
//	format      -> malformed linija
//	none        -> prihvaćena poruka / nepoznat reason
func Layer(status, reason string) string {
	if status == StatusAccept {
		return "none"
	}
	switch reason {
	case ReasonAuth:
		return "authenticity"
	case ReasonCRC, ReasonMalformed:
		return "integrity"
	case ReasonReplay:
		return "sequence"
	case ReasonUnknownID:
		return "identity"
	case ReasonRateLimit:
		return "rate"
	default:
		return "none"
	}
}

// Normalize sređuje Event pre upisa:
//   - status u mala slova, validan enum (inače greška)
//   - reason: "" -> nil; nepoznat enum -> greška (ne tiho propušten)
//   - mac_valid mora biti konzistentan sa reason=auth
//   - Layer se izračunava uvek
//
// Vraća grešku ako Event ne može da se skladišti po api.md ugovoru.
func Normalize(ev *store.Event) error {
	ev.Status = strings.ToLower(strings.TrimSpace(ev.Status))
	if !ValidStatus(ev.Status) {
		return errInvalid("status", ev.Status)
	}

	if ev.Reason != nil {
		r := strings.ToLower(strings.TrimSpace(*ev.Reason))
		if r == "" {
			ev.Reason = nil
		} else if !ValidReason(r) {
			return errInvalid("reason", r)
		} else {
			ev.Reason = &r
		}
	}

	if ev.SchemaVersion == 0 {
		ev.SchemaVersion = 1
	}
	if ev.Source == "" {
		ev.Source = "stm32"
	}

	// auth podrazumeva da MAC nije prošao; suprotno (auth + mac_valid=true)
	// je kontradikcija — mac_valid pobeđuje jer je to hardarski rezultat.
	if ev.Reason != nil && *ev.Reason == ReasonAuth {
		ev.MacValid = false
	}

	ev.Layer = Layer(ev.Status, reasonOrEmpty(ev.Reason))
	return nil
}

func reasonOrEmpty(r *string) string {
	if r == nil {
		return ""
	}
	return *r
}

type invalidFieldError struct {
	field string
	value string
}

func (e *invalidFieldError) Error() string {
	return "invalid " + e.field + ": " + e.value
}

func errInvalid(field, value string) error {
	return &invalidFieldError{field: field, value: value}
}
