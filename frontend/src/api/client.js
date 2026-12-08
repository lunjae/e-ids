/**
 * REST klijent (docs/api.md §1, §3, §4).
 *
 * Baza: relativne putanje (u dev režimu ih Vite proxy-juje na Go backend,
 * u produkciji služi isti origin). Ako treba eksplicitno: VITE_API_BASE.
 */
const BASE = (import.meta.env.VITE_API_BASE || '').replace(/\/$/, '');

async function getJSON(path) {
  const res = await fetch(`${BASE}${path}`, {
    headers: { Accept: 'application/json' },
  });
  if (!res.ok) {
    const text = await res.text().catch(() => '');
    throw new Error(`GET ${path} -> HTTP ${res.status} ${text.slice(0, 200)}`);
  }
  return res.json();
}

/**
 * GET /api/events?limit=&status=&reason=
 * @returns {Promise<{events: Array, total: number}>}
 */
export async function fetchEvents({ limit = 50, status = '', reason = '' } = {}) {
  const params = new URLSearchParams();
  params.set('limit', String(limit));
  if (status) params.set('status', status);
  if (reason) params.set('reason', reason);
  return getJSON(`/api/events?${params.toString()}`);
}

/**
 * GET /api/stats — accepted / rejected / spoofed / by_reason.
 */
export async function fetchStats() {
  return getJSON('/api/stats');
}

/**
 * GET /api/chain-status — status lanca i prvi čvor koji puca
 * (docs/api.md §6). Poll-uje se na ~2s.
 * @returns {Promise<{esp32_net: string, stm32_link: string,
 *   first_break: string|null, heartbeat_age_s: number|null,
 *   event_age_s: number|null}>}
 */
export async function fetchChainStatus() {
  return getJSON('/api/chain-status');
}
