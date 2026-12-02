/**
 * WebSocket klijent za GET /ws (docs/api.md §5).
 *
 * Format: {"type":"event","data":{...Event...}}.
 * Pravilo iz api.md: klijent IGNORIŠE nepoznate "type" vrednosti — tako se
 * mogu dodavati novi tipovi (npr. "stats_update") bez lomljenja dashboard-a.
 *
 * Rekonekcija sa eksponencijalnim backoff-om; auto-start pri otvaranju.
 */

const BASE = (import.meta.env.VITE_API_BASE || '').replace(/\/$/, '');

function wsURL() {
  if (BASE) {
    return BASE.replace(/^http/, 'ws') + '/ws';
  }
  const proto = window.location.protocol === 'https:' ? 'wss:' : 'ws:';
  return `${proto}//${window.location.host}/ws`;
}

export function connectEvents({ onEvent, onStatus } = {}) {
  let ws = null;
  let closed = false;
  let attempt = 0;

  const setStatus = (s) => {
    if (onStatus) onStatus(s);
  };

  function open() {
    if (closed) return;
    setStatus(attempt === 0 ? 'connecting' : 'reconnecting');

    ws = new WebSocket(wsURL());

    ws.onopen = () => {
      attempt = 0;
      setStatus('open');
    };

    ws.onmessage = (msg) => {
      let payload;
      try {
        payload = JSON.parse(msg.data);
      } catch {
        return; // neispravan JSON — ignorši, ne ruši dashboard
      }
      if (!payload || typeof payload.type !== 'string') return;
      if (payload.type === 'event' && onEvent) {
        onEvent(payload.data);
      }
      // nepoznati tipovi se ignorišu (api.md §5)
    };

    ws.onerror = () => {
      setStatus('error');
    };

    ws.onclose = () => {
      setStatus('closed');
      if (closed) return;
      attempt += 1;
      const delay = Math.min(1000 * 2 ** Math.min(attempt, 5), 15000);
      setTimeout(open, delay);
    };
  }

  open();

  return {
    close() {
      closed = true;
      if (ws) ws.close();
    },
  };
}
