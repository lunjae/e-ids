import React from 'react';

const REASON_LABELS = {
  crc: 'CRC',
  malformed: 'Malformed',
  replay: 'Replay',
  unknown_id: 'Nepoznat ID',
  rate_limit: 'Rate limit',
  auth: 'Auth (MAC)',
  none: 'Prihvaćeno',
};

/**
 * Tabela događaja (docs/api.md §3) + filteri status/reason.
 * Props: events, loading, error, filters, onFiltersChange, wsStatus.
 */
export default function EventLog({ events, loading, error, filters, onFiltersChange, wsStatus }) {
  const set = (patch) => onFiltersChange({ ...filters, ...patch });

  return (
    <section className="panel">
      <header className="panel-head">
        <h2>Log događaja</h2>
        <div className="filters">
          <select value={filters.status} onChange={(e) => set({ status: e.target.value })}>
            <option value="">status: svi</option>
            <option value="accept">accept</option>
            <option value="reject">reject</option>
          </select>
          <select value={filters.reason} onChange={(e) => set({ reason: e.target.value })}>
            <option value="">reason: svi</option>
            {Object.keys(REASON_LABELS).map((r) => (
              <option key={r} value={r === 'none' ? '' : r}>
                {REASON_LABELS[r]}
              </option>
            ))}
          </select>
          <select
            value={String(filters.limit)}
            onChange={(e) => set({ limit: Number(e.target.value) })}
          >
            {[25, 50, 100, 200].map((n) => (
              <option key={n} value={n}>
                {n} redova
              </option>
            ))}
          </select>
          <span className={`ws ws-${wsStatus}`} title="WebSocket status">
            ws: {wsStatus}
          </span>
        </div>
      </header>

      {error && <p className="error">{error}</p>}
      {loading && <p className="muted">Učitavam…</p>}

      <div className="table-wrap">
        <table>
          <thead>
            <tr>
              <th>Vreme (UTC)</th>
              <th>Status</th>
              <th>Reason</th>
              <th>Sloj</th>
              <th>ID</th>
              <th>SEQ</th>
              <th>VALUE</th>
              <th>MAC</th>
              <th>raw_line</th>
            </tr>
          </thead>
          <tbody>
            {events.length === 0 && !loading && (
              <tr>
                <td colSpan={9} className="muted">
                  Nema događaja — backend još nije primio ništa (ili su filteri preuski).
                </td>
              </tr>
            )}
            {events.map((ev) => (
              <tr key={ev.event_id + ev.received_at} className={ev.status === 'accept' ? 'row-accept' : 'row-reject'}>
                <td className="mono">{ev.received_at}</td>
                <td>
                  <span className={`badge badge-${ev.status}`}>{ev.status}</span>
                </td>
                <td>{ev.reason ? REASON_LABELS[ev.reason] || ev.reason : '—'}</td>
                <td>{ev.layer || '—'}</td>
                <td className="mono">{ev.message?.id ?? '—'}</td>
                <td className="mono">{ev.message?.seq ?? '—'}</td>
                <td className="mono">{ev.message?.value ?? '—'}</td>
                <td>
                  <span className={`mac ${ev.mac_valid ? 'mac-ok' : 'mac-bad'}`}>
                    {ev.mac_valid ? 'valid' : 'invalid'}
                  </span>
                </td>
                <td className="mono raw" title={ev.raw_line}>
                  {ev.raw_line}
                </td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>
    </section>
  );
}
