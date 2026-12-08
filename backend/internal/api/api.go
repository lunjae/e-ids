// Package api implementira REST (docs/api.md §3-4) i WebSocket (§5).
package api

import (
	"encoding/json"
	"log"
	"net/http"
	"strconv"

	"github.com/canandi/e-ids/backend/internal/classify"
	"github.com/canandi/e-ids/backend/internal/store"
)

// Server je REST deo API-ja.
type Server struct {
	store *store.Store
	hub   *Hub
}

// NewServer kreira REST server nad bazom i hub-om.
func NewServer(st *store.Store, hub *Hub) *Server {
	return &Server{store: st, hub: hub}
}

// Register upisuje REST i WS rute na mux (docs/api.md §3-6).
func (s *Server) Register(mux *http.ServeMux) {
	mux.HandleFunc("GET /api/events", s.Events)
	mux.HandleFunc("GET /api/stats", s.Stats)
	mux.HandleFunc("GET /api/chain-status", s.ChainStatus)
	mux.HandleFunc("GET /ws", s.hub.ServeWS)
}

// Events: GET /api/events?limit=50&status=reject&reason=auth
// Odgovor: {"events":[...], "total":N} (docs/api.md §3).
func (s *Server) Events(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query()

	limit := 50
	if v := q.Get("limit"); v != "" {
		n, err := strconv.Atoi(v)
		if err != nil || n < 1 || n > 1000 {
			writeJSON(w, http.StatusBadRequest, map[string]any{"error": "limit must be 1..1000"})
			return
		}
		limit = n
	}

	f := store.Filter{Limit: limit}

	if v := q.Get("status"); v != "" {
		if !classify.ValidStatus(v) {
			writeJSON(w, http.StatusBadRequest, map[string]any{"error": "invalid status: " + v})
			return
		}
		f.Status = v
	}
	if v := q.Get("reason"); v != "" {
		if !classify.ValidReason(v) {
			writeJSON(w, http.StatusBadRequest, map[string]any{"error": "invalid reason: " + v})
			return
		}
		f.Reason = v
	}

	events, total, err := s.store.ListEvents(r.Context(), f)
	if err != nil {
		log.Printf("api: list events: %v", err)
		writeJSON(w, http.StatusInternalServerError, map[string]any{"error": "storage error"})
		return
	}
	if events == nil {
		events = []store.Event{}
	}
	writeJSON(w, http.StatusOK, map[string]any{
		"events": events,
		"total":  total,
	})
}

// Stats: GET /api/stats (docs/api.md §4).
func (s *Server) Stats(w http.ResponseWriter, r *http.Request) {
	st, err := s.store.Stats(r.Context())
	if err != nil {
		log.Printf("api: stats: %v", err)
		writeJSON(w, http.StatusInternalServerError, map[string]any{"error": "storage error"})
		return
	}
	writeJSON(w, http.StatusOK, st)
}

// ChainStatus: GET /api/chain-status (docs/api.md §6).
// Status lanca i prvi čvor koji puca, samo iz podataka koje backend već ima.
func (s *Server) ChainStatus(w http.ResponseWriter, r *http.Request) {
	cs, err := s.store.ChainStatus(r.Context())
	if err != nil {
		log.Printf("api: chain status: %v", err)
		writeJSON(w, http.StatusInternalServerError, map[string]any{"error": "storage error"})
		return
	}
	writeJSON(w, http.StatusOK, cs)
}

func writeJSON(w http.ResponseWriter, code int, v any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.WriteHeader(code)
	_ = json.NewEncoder(w).Encode(v)
}
