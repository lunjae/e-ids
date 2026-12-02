// Package config učitava konfiguraciju backenda iz okruženja i opcionog
// backend/.env fajla (bez zavisnosti od spoljnih paketa).
//
// Tajne (EIDS_HMAC_KEY) nikad ne idu u git — vidi backend/.env.example i
// .gitignore (uzorak: *.env).
package config

import (
	"os"
	"strconv"
	"strings"
)

// Config je kompletna konfiguracija HTTP+WS servera.
type Config struct {
	Addr    string // npr. ":8080"
	DBPath  string // npr. "backend/eids.db"
	HMACKey string // deljeni ključ sa STM32/ESP32 (prazno = provera isključena)

	// RequireMAC: ako je true, event bez ";MAC=" polja u raw_line-u tretira
	// se kao reason=auth (docs/test-plan.md §2). Ako je false, backend
	// verifikuje samo prisutne MAC-ove.
	RequireMAC bool

	// CORSOrigin je dozvoljeni Origin za REST/WS (dev: "http://localhost:5173").
	CORSOrigin string
}

// Load čita .env (ako postoji), pa okruženje (okruženje ima prednost).
func Load() (Config, error) {
	loadDotEnv("backend/.env")
	loadDotEnv(".env")

	cfg := Config{
		Addr:        getenv("EIDS_HTTP_ADDR", ":8080"),
		DBPath:      getenv("EIDS_DB_PATH", "backend/eids.db"),
		HMACKey:     os.Getenv("EIDS_HMAC_KEY"),
		RequireMAC:  getenvBool("EIDS_REQUIRE_MAC", true),
		CORSOrigin:  getenv("EIDS_CORS_ORIGIN", "http://localhost:5173"),
	}
	return cfg, nil
}

func getenv(key, def string) string {
	if v := os.Getenv(key); v != "" {
		return v
	}
	return def
}

func getenvBool(key string, def bool) bool {
	v := os.Getenv(key)
	if v == "" {
		return def
	}
	b, err := strconv.ParseBool(v)
	if err != nil {
		return def
	}
	return b
}

// loadDotEnv parsira minimalan KEY=VALUE format (bez ekspanzije, bez navoda).
// Redovi koji počinju sa # su komentari. Vrednosti koje već postoje u
// okruženju NE prepisuju se.
func loadDotEnv(path string) {
	data, err := os.ReadFile(path)
	if err != nil {
		return
	}
	for _, line := range strings.Split(string(data), "\n") {
		line = strings.TrimSpace(line)
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		eq := strings.Index(line, "=")
		if eq <= 0 {
			continue
		}
		key := strings.TrimSpace(line[:eq])
		val := strings.TrimSpace(line[eq+1:])
		val = strings.Trim(val, `"'`)
		if key == "" {
			continue
		}
		if _, exists := os.LookupEnv(key); exists {
			continue
		}
		_ = os.Setenv(key, val)
	}
}
