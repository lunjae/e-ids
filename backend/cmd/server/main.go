// E-IDS Go backend: HTTP POST prijem (ESP32), SQLite (modernc.org/sqlite),
// REST + WebSocket (React frontend).
//
// Rute su definisane u docs/api.md:
//   POST /api/events     — Event od gateway-a (+ druga HMAC provera)
//   POST /api/heartbeat  — heartbeat od gateway-a
//   GET  /api/events     — lista sa filterima
//   GET  /api/stats      — accepted / rejected / spoofed / by_reason
//   GET  /api/chain-status — status lanca i prvi čvor koji puca
//   GET  /ws             — WebSocket push {"type":"event","data":{...}}
package main

import (
	"context"
	"errors"
	"log"
	"net/http"
	"os"
	"os/signal"
	"syscall"
	"time"

	"github.com/canandi/e-ids/backend/internal/api"
	"github.com/canandi/e-ids/backend/internal/config"
	"github.com/canandi/e-ids/backend/internal/ingest"
	"github.com/canandi/e-ids/backend/internal/store"
)

func main() {
	cfg, err := config.Load()
	if err != nil {
		log.Fatalf("config: %v", err)
	}

	st, err := store.New(cfg.DBPath)
	if err != nil {
		log.Fatalf("store: %v", err)
	}
	defer st.Close()

	hub := api.NewHub(cfg.CORSOrigin)
	ingestHandler := ingest.NewHandler(st, hub, cfg.HMACKey, cfg.RequireMAC)

	mux := http.NewServeMux()
	mux.HandleFunc("POST /api/events", ingestHandler.Events)
	mux.HandleFunc("POST /api/heartbeat", ingestHandler.Heartbeat)
	api.NewServer(st, hub).Register(mux)

	srv := &http.Server{
		Addr:              cfg.Addr,
		Handler:           withCORS(withLogging(mux), cfg.CORSOrigin),
		ReadHeaderTimeout: 5 * time.Second,
		ReadTimeout:       10 * time.Second,
		WriteTimeout:      10 * time.Second,
		IdleTimeout:       60 * time.Second,
	}

	go func() {
		log.Printf("E-IDS backend sluša na %s (baza: %s, HMAC provera: %s)",
			cfg.Addr, cfg.DBPath, hmacStatus(cfg))
		if err := srv.ListenAndServe(); err != nil && !errors.Is(err, http.ErrServerClosed) {
			log.Fatalf("http: %v", err)
		}
	}()

	stop := make(chan os.Signal, 1)
	signal.Notify(stop, os.Interrupt, syscall.SIGTERM)
	<-stop
	log.Println("gašenje...")

	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	_ = srv.Shutdown(ctx)
	hub.Close()
}

func hmacStatus(cfg config.Config) string {
	switch {
	case cfg.HMACKey == "":
		return "ISKLJUČENA (EIDS_HMAC_KEY nije podešen)"
	case cfg.RequireMAC:
		return "UKLJUČENA (obavezno ;MAC= polje)"
	default:
		return "UKLJUČENA (bez obaveznog ;MAC= polja)"
	}
}

func withLogging(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		start := time.Now()
		next.ServeHTTP(w, r)
		log.Printf("%s %s %s", r.Method, r.URL.RequestURI(), time.Since(start).Round(time.Millisecond))
	})
}

func withCORS(next http.Handler, origin string) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if origin != "" {
			w.Header().Set("Access-Control-Allow-Origin", origin)
			w.Header().Set("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
			w.Header().Set("Access-Control-Allow-Headers", "Content-Type, X-EIDS-Token")
		}
		if r.Method == http.MethodOptions {
			w.WriteHeader(http.StatusNoContent)
			return
		}
		next.ServeHTTP(w, r)
	})
}
