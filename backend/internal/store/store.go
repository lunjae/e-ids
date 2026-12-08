// Package store je sloj nad SQLite bazom (modernc.org/sqlite, čisto Go —
// bez CGo-a). Čuva Event zapise i heartbeat-ove.
package store

import (
	"context"
	"database/sql"
	"fmt"
	"time"

	_ "modernc.org/sqlite"
)

// Event je Event JSON objekat iz docs/api.md §1 (+ received_at iz §3).
type Event struct {
	SchemaVersion  int      `json:"schema_version"`
	EventID        string   `json:"event_id"`
	DeviceUptimeMs uint64   `json:"device_uptime_ms"`
	Source         string   `json:"source"`
	Status         string   `json:"status"`            // "accept" | "reject"
	Reason         *string  `json:"reason"`            // null | enum
	MacValid       bool     `json:"mac_valid"`
	Message        *Message `json:"message"`           // null ako MSG polje ne postoji
	RawLine        string   `json:"raw_line"`
	ReceivedAt     string   `json:"received_at"`       // RFC3339, Go backend vreme

	// Layer je izvedeno (docs/test-plan.md §4, "sloj zaštite"): koja provera
	// je odbacila poruku. Nije deo api.md ugovora — klijenti ga ignorišu.
	Layer string `json:"layer,omitempty"`
}

// Message je ugniježđeni objekat iz Event-a.
type Message struct {
	ID    *string  `json:"id,omitempty"`
	Seq   *uint32  `json:"seq,omitempty"`
	Type  *string  `json:"type,omitempty"`
	Value *float64 `json:"value,omitempty"`
}

// Filter za GET /api/events.
type Filter struct {
	Limit  int
	Status string
	Reason string
}

// Stats odgovor za GET /api/stats (docs/api.md §4).
type Stats struct {
	SchemaVersion int            `json:"schema_version"`
	Accepted      int            `json:"accepted"`
	Rejected      int            `json:"rejected"`
	Spoofed       int            `json:"spoofed"`
	ByReason      map[string]int `json:"by_reason"`
	LastEventAt   *string        `json:"last_event_at"`
}

// Pragovi za GET /api/chain-status (docs/api.md §6).
const (
	// HeartbeatTimeoutS: gateway šalje heartbeat na ~10s (api.md §2), pa je
	// 25s dovoljno za dva promašena slanja pre nego što se veza proglasi mrtvom.
	HeartbeatTimeoutS = 25
	// EventTimeoutS: događaji zavise od UART saobraćaja Arduino -> STM32 ->
	// ESP32; 15s tišine znači da ta linija ne radi.
	EventTimeoutS = 15
)

// Vrednosti polja u ChainStatus (docs/api.md §6).
const (
	StatusOK      = "ok"
	StatusDown    = "down"
	StatusSilent  = "silent"
	StatusUnknown = "unknown"

	BreakEsp32Net  = "esp32_net"
	BreakStm32Link = "stm32_link"
)

// ChainStatus odgovor za GET /api/chain-status (docs/api.md §6).
//
// Računa se isključivo iz podataka koje backend već prima — poslednjeg
// heartbeat-a (§2) i poslednjeg eventa bilo kojeg statusa (§1). Arduino i
// STM32 se iz ovih podataka ne mogu razlikovati, pa su spojeni u jedan
// čvor "stm32_link".
type ChainStatus struct {
	SchemaVersion int      `json:"schema_version"`
	Esp32Net      string   `json:"esp32_net"`       // "ok" | "down"
	Stm32Link     string   `json:"stm32_link"`      // "ok" | "silent" | "unknown"
	FirstBreak    *string  `json:"first_break"`     // "esp32_net" | "stm32_link" | null
	HeartbeatAgeS *float64 `json:"heartbeat_age_s"` // null = nikad nije stigao
	EventAgeS     *float64 `json:"event_age_s"`     // null = nikad nije stigao
}

// Store je otvorena baza.
type Store struct {
	db *sql.DB
}

// New otvara (ili kreira) bazu i primenjuje šemu.
func New(dbPath string) (*Store, error) {
	db, err := sql.Open("sqlite", dbPath)
	if err != nil {
		return nil, fmt.Errorf("open sqlite: %w", err)
	}
	// modernc sqlite: jedna veza je dovoljna i izbegava SQLITE_BUSY u lab okruženju.
	db.SetMaxOpenConns(1)

	s := &Store{db: db}
	if err := s.migrate(); err != nil {
		_ = db.Close()
		return nil, err
	}
	return s, nil
}

func (s *Store) migrate() error {
	const schema = `
CREATE TABLE IF NOT EXISTS events (
  id               INTEGER PRIMARY KEY AUTOINCREMENT,
  event_id         TEXT    NOT NULL,
  schema_version   INTEGER NOT NULL DEFAULT 1,
  device_uptime_ms INTEGER NOT NULL DEFAULT 0,
  source           TEXT    NOT NULL DEFAULT 'stm32',
  status           TEXT    NOT NULL CHECK (status IN ('accept','reject')),
  reason           TEXT,
  mac_valid        INTEGER NOT NULL DEFAULT 0,
  msg_id           TEXT,
  msg_seq          INTEGER,
  msg_type         TEXT,
  msg_value        REAL,
  raw_line         TEXT    NOT NULL,
  layer            TEXT    NOT NULL DEFAULT 'none',
  received_at      TEXT    NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_events_received_at ON events(received_at);
CREATE INDEX IF NOT EXISTS idx_events_status      ON events(status);
CREATE INDEX IF NOT EXISTS idx_events_reason      ON events(reason);

CREATE TABLE IF NOT EXISTS heartbeats (
  id          INTEGER PRIMARY KEY AUTOINCREMENT,
  uptime_s    INTEGER NOT NULL,
  ip          TEXT    NOT NULL DEFAULT '',
  free_heap   INTEGER NOT NULL DEFAULT 0,
  received_at TEXT    NOT NULL
);`
	if _, err := s.db.Exec(schema); err != nil {
		return fmt.Errorf("migrate: %w", err)
	}
	return nil
}

// Close zatvara bazu.
func (s *Store) Close() error { return s.db.Close() }

// InsertEvent upisuje Event i vraća upisani received_at (RFC3339 UTC).
func (s *Store) InsertEvent(ctx context.Context, ev *Event) (string, error) {
	if ev.ReceivedAt == "" {
		ev.ReceivedAt = time.Now().UTC().Format(time.RFC3339)
	}
	var (
		msgID    sql.NullString
		msgSeq   sql.NullInt64
		msgType  sql.NullString
		msgValue sql.NullFloat64
		reason   sql.NullString
	)
	if ev.Message != nil {
		if ev.Message.ID != nil {
			msgID = sql.NullString{String: *ev.Message.ID, Valid: true}
		}
		if ev.Message.Seq != nil {
			msgSeq = sql.NullInt64{Int64: int64(*ev.Message.Seq), Valid: true}
		}
		if ev.Message.Type != nil {
			msgType = sql.NullString{String: *ev.Message.Type, Valid: true}
		}
		if ev.Message.Value != nil {
			msgValue = sql.NullFloat64{Float64: *ev.Message.Value, Valid: true}
		}
	}
	if ev.Reason != nil {
		reason = sql.NullString{String: *ev.Reason, Valid: true}
	}

	_, err := s.db.ExecContext(ctx, `
INSERT INTO events (event_id, schema_version, device_uptime_ms, source, status,
                    reason, mac_valid, msg_id, msg_seq, msg_type, msg_value,
                    raw_line, layer, received_at)
VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?)`,
		ev.EventID, ev.SchemaVersion, int64(ev.DeviceUptimeMs), ev.Source, ev.Status,
		reason, boolToInt(ev.MacValid), msgID, msgSeq, msgType, msgValue,
		ev.RawLine, ev.Layer, ev.ReceivedAt)
	if err != nil {
		return "", fmt.Errorf("insert event: %w", err)
	}
	return ev.ReceivedAt, nil
}

// ListEvents vraća najnovije događaje (limit + opciono status/reason filter)
// i ukupan broj zapisa koji zadovoljava filter.
func (s *Store) ListEvents(ctx context.Context, f Filter) ([]Event, int, error) {
	where, args := filterSQL(f)

	var total int
	if err := s.db.QueryRowContext(ctx, "SELECT COUNT(*) FROM events"+where, args...).Scan(&total); err != nil {
		return nil, 0, fmt.Errorf("count events: %w", err)
	}

	limit := f.Limit
	if limit <= 0 || limit > 1000 {
		limit = 50
	}
	q := `SELECT event_id, schema_version, device_uptime_ms, source, status,
                 reason, mac_valid, msg_id, msg_seq, msg_type, msg_value,
                 raw_line, layer, received_at
          FROM events` + where + ` ORDER BY id DESC LIMIT ?`
	rows, err := s.db.QueryContext(ctx, q, append(args, limit)...)
	if err != nil {
		return nil, 0, fmt.Errorf("list events: %w", err)
	}
	defer rows.Close()

	out := make([]Event, 0, limit)
	for rows.Next() {
		var (
			ev                    Event
			reason                sql.NullString
			macValid              int
			msgID                 sql.NullString
			msgSeq                sql.NullInt64
			msgType               sql.NullString
			msgValue              sql.NullFloat64
			uptime                int64
		)
		if err := rows.Scan(&ev.EventID, &ev.SchemaVersion, &uptime, &ev.Source, &ev.Status,
			&reason, &macValid, &msgID, &msgSeq, &msgType, &msgValue,
			&ev.RawLine, &ev.Layer, &ev.ReceivedAt); err != nil {
			return nil, 0, fmt.Errorf("scan event: %w", err)
		}
		ev.DeviceUptimeMs = uint64(uptime)
		ev.MacValid = macValid != 0
		if reason.Valid {
			r := reason.String
			ev.Reason = &r
		}
		if msgID.Valid || msgSeq.Valid || msgType.Valid || msgValue.Valid {
			m := &Message{}
			if msgID.Valid {
				id := msgID.String
				m.ID = &id
			}
			if msgSeq.Valid {
				sq := uint32(msgSeq.Int64)
				m.Seq = &sq
			}
			if msgType.Valid {
				t := msgType.String
				m.Type = &t
			}
			if msgValue.Valid {
				v := msgValue.Float64
				m.Value = &v
			}
			ev.Message = m
		}
		out = append(out, ev)
	}
	if err := rows.Err(); err != nil {
		return nil, 0, fmt.Errorf("iterate events: %w", err)
	}
	return out, total, nil
}

// Stats agregira brojače za GET /api/stats.
func (s *Store) Stats(ctx context.Context) (Stats, error) {
	st := Stats{SchemaVersion: 1, ByReason: map[string]int{}}

	row := s.db.QueryRowContext(ctx, `
SELECT
  COALESCE(SUM(CASE WHEN status = 'accept' THEN 1 ELSE 0 END), 0),
  COALESCE(SUM(CASE WHEN status = 'reject' THEN 1 ELSE 0 END), 0),
  COALESCE(SUM(CASE WHEN reason = 'auth'   THEN 1 ELSE 0 END), 0),
  MAX(received_at)
FROM events`)
	var last sql.NullString
	if err := row.Scan(&st.Accepted, &st.Rejected, &st.Spoofed, &last); err != nil {
		return st, fmt.Errorf("stats: %w", err)
	}
	if last.Valid {
		st.LastEventAt = &last.String
	}

	rows, err := s.db.QueryContext(ctx, `
SELECT COALESCE(reason, 'none'), COUNT(*) FROM events
 WHERE status = 'reject' GROUP BY reason`)
	if err != nil {
		return st, fmt.Errorf("stats by_reason: %w", err)
	}
	defer rows.Close()
	for rows.Next() {
		var r string
		var c int
		if err := rows.Scan(&r, &c); err != nil {
			return st, err
		}
		st.ByReason[r] = c
	}
	return st, rows.Err()
}

// InsertHeartbeat čuva poslednji heartbeat (dijagnostika; api.md §2).
func (s *Store) InsertHeartbeat(ctx context.Context, uptimeS uint64, ip string, freeHeap uint64) error {
	_, err := s.db.ExecContext(ctx,
		`INSERT INTO heartbeats (uptime_s, ip, free_heap, received_at) VALUES (?,?,?,?)`,
		int64(uptimeS), ip, int64(freeHeap), time.Now().UTC().Format(time.RFC3339))
	return err
}

// ChainStatus računa status lanca i prvi čvor koji puca (docs/api.md §6).
//
// Logika:
//   - esp32_net:  "ok" ako je starost heartbeat-a < HeartbeatTimeoutS,
//     inače "down" (vredno i kad heartbeat nikad nije stigao)
//   - stm32_link: ocenjuje se SAMO kad je esp32_net "ok" — tad "ok" ako je
//     starost eventa < EventTimeoutS, u suprotnom "silent"; kad je esp32_net
//     "down", čvor se ne može oceniti i dobija "unknown"
//   - first_break: prvi nizvodni čvor koji ne radi (esp32_net pre stm32_link),
//     null kad lanac radi
func (s *Store) ChainStatus(ctx context.Context) (ChainStatus, error) {
	cs := ChainStatus{
		SchemaVersion: 1,
		Esp32Net:      StatusDown,
		Stm32Link:     StatusUnknown,
	}

	hbAt, err := s.lastSeen(ctx, `SELECT MAX(received_at) FROM heartbeats`)
	if err != nil {
		return cs, fmt.Errorf("chain status heartbeat: %w", err)
	}
	evAt, err := s.lastSeen(ctx, `SELECT MAX(received_at) FROM events`)
	if err != nil {
		return cs, fmt.Errorf("chain status events: %w", err)
	}

	if hbAt != nil {
		age := ageSeconds(*hbAt)
		cs.HeartbeatAgeS = &age
	}
	if evAt != nil {
		age := ageSeconds(*evAt)
		cs.EventAgeS = &age
	}

	switch {
	case cs.HeartbeatAgeS == nil || *cs.HeartbeatAgeS >= HeartbeatTimeoutS:
		// ESP32 ne javlja -> čvor nizvodno se ne može oceniti.
		cs.Esp32Net = StatusDown
		cs.Stm32Link = StatusUnknown
	default:
		cs.Esp32Net = StatusOK
		if cs.EventAgeS == nil || *cs.EventAgeS >= EventTimeoutS {
			cs.Stm32Link = StatusSilent
		} else {
			cs.Stm32Link = StatusOK
		}
	}

	switch {
	case cs.Esp32Net == StatusDown:
		b := BreakEsp32Net
		cs.FirstBreak = &b
	case cs.Stm32Link == StatusSilent:
		b := BreakStm32Link
		cs.FirstBreak = &b
	}
	return cs, nil
}

// lastSeen parsira MAX(received_at) iz zadatog upita; nil ako nema redova.
func (s *Store) lastSeen(ctx context.Context, query string) (*time.Time, error) {
	var raw sql.NullString
	if err := s.db.QueryRowContext(ctx, query).Scan(&raw); err != nil {
		return nil, err
	}
	if !raw.Valid {
		return nil, nil
	}
	t, err := time.Parse(time.RFC3339, raw.String)
	if err != nil {
		return nil, fmt.Errorf("parse received_at %q: %w", raw.String, err)
	}
	return &t, nil
}

// ageSeconds pretvara trenutak u starost u sekundama (nikad negativna,
// upitno vreme je uvek u prošlosti osim ako se pomeri sat).
func ageSeconds(t time.Time) float64 {
	age := time.Since(t).Seconds()
	if age < 0 {
		return 0
	}
	return age
}

func filterSQL(f Filter) (string, []any) {
	var conds []string
	var args []any
	if f.Status != "" {
		conds = append(conds, "status = ?")
		args = append(args, f.Status)
	}
	if f.Reason != "" {
		conds = append(conds, "reason = ?")
		args = append(args, f.Reason)
	}
	if len(conds) == 0 {
		return "", nil
	}
	w := " WHERE "
	for i, c := range conds {
		if i > 0 {
			w += " AND "
		}
		w += c
	}
	return w, args
}

func boolToInt(b bool) int {
	if b {
		return 1
	}
	return 0
}
