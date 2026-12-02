// Package api implementira REST (docs/api.md §3-4) i WebSocket (§5).
package api

import (
	"net/http"
	"sync"
	"time"

	"github.com/gorilla/websocket"
)

// Hub je WebSocket čvorište: jedna veza po klijentu, broadcast u svim.
type Hub struct {
	mu      sync.Mutex
	clients map[*websocket.Conn]struct{}

	origin string // dozvoljeni Origin (CORS pravilo za WS handhshake)
}

// NewHub kreira hub. origin "" znači "dozvoli bilo koji" (lab).
func NewHub(origin string) *Hub {
	return &Hub{
		clients: make(map[*websocket.Conn]struct{}),
		origin:  origin,
	}
}

var upgrader = websocket.Upgrader{
	ReadBufferSize:  1024,
	WriteBufferSize: 4096,
	// React dev server (5173) mora moći da otvori WS; u produkciji suđi
	// frontend i backend na istom origin-u.
	HandshakeTimeout: 5 * time.Second,
}

// Broadcast šalje payload svim konekcijama. Neispravne konekcije se uklanjaju.
// Blokira kratko (jedan write po klijentu) — poziva se iz HTTP handler-a.
func (h *Hub) Broadcast(payload []byte) {
	h.mu.Lock()
	defer h.mu.Unlock()

	for c := range h.clients {
		_ = c.SetWriteDeadline(time.Now().Add(2 * time.Second))
		if err := c.WriteMessage(websocket.TextMessage, payload); err != nil {
			_ = c.Close()
			delete(h.clients, c)
		}
	}
}

// ServeWS je GET /ws handler (docs/api.md §5).
// Format poruke: {"type":"event","data":{...Event...}}; klijenti ignorišu
// nepoznate "type" vrednosti.
func (h *Hub) ServeWS(w http.ResponseWriter, r *http.Request) {
	upgrader.CheckOrigin = func(req *http.Request) bool {
		if h.origin == "" || h.origin == "*" {
			return true
		}
		origin := req.Header.Get("Origin")
		return origin == "" || origin == h.origin
	}

	conn, err := upgrader.Upgrade(w, r, nil)
	if err != nil {
		return // Upgrade već je poslao odgovor
	}

	h.mu.Lock()
	h.clients[conn] = struct{}{}
	h.mu.Unlock()

	// Server ne šalje ništa osim broadcast-a; klijentove poruke se dreniraju
	// (ping/pong i close) da veza ne zapuca.
	go h.drain(conn)
}

func (h *Hub) drain(conn *websocket.Conn) {
	defer func() {
		h.mu.Lock()
		delete(h.clients, conn)
		h.mu.Unlock()
		_ = conn.Close()
	}()

	conn.SetReadLimit(1024)
	for {
		if _, _, err := conn.ReadMessage(); err != nil {
			return
		}
	}
}

// Close zatvara sve konekcije (gašenje servera).
func (h *Hub) Close() {
	h.mu.Lock()
	defer h.mu.Unlock()
	for c := range h.clients {
		_ = c.WriteControl(websocket.CloseMessage,
			websocket.FormatCloseMessage(websocket.CloseGoingAway, "shutdown"),
			time.Now().Add(time.Second))
		_ = c.Close()
		delete(h.clients, c)
	}
}
