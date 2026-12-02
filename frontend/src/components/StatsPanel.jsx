import React from 'react';

/**
 * Statistika (docs/api.md §4): accepted / rejected / spoofed + by_reason.
 *
 * `spoofed` je ključna metrika pentesta — koliko puta je neko pokušao da
 * zaobiđe STM32 (reason=auth), odvojeno od "odbacila je STM32".
 */
export default function StatsPanel({ stats, lastEventAt }) {
  const s = stats || { accepted: 0, rejected: 0, spoofed: 0, by_reason: {} };
  const reasons = Object.entries(s.by_reason || {}).sort((a, b) => b[1] - a[1]);

  return (
    <section className="panel">
      <header className="panel-head">
        <h2>Statistika</h2>
        <span className="muted">poslednji event: {s.last_event_at || lastEventAt || '—'}</span>
      </header>

      <div className="cards">
        <div className="card card-accept">
          <span className="card-num">{s.accepted}</span>
          <span className="card-label">accepted</span>
        </div>
        <div className="card card-reject">
          <span className="card-num">{s.rejected}</span>
          <span className="card-label">rejected (STM32)</span>
        </div>
        <div className="card card-spoof">
          <span className="card-num">{s.spoofed}</span>
          <span className="card-label">spoofed (auth)</span>
        </div>
      </div>

      <h3>Razlozi odbijanja</h3>
      {reasons.length === 0 ? (
        <p className="muted">Još nema odbijenih poruka.</p>
      ) : (
        <ul className="reason-list">
          {reasons.map(([reason, count]) => (
            <li key={reason}>
              <span className="reason-name">{reason}</span>
              <span className="reason-bar">
                <span
                  className={`reason-fill reason-${reason}`}
                  style={{
                    width: `${Math.max(6, (count / Math.max(...reasons.map((r) => r[1]))) * 100)}%`,
                  }}
                />
              </span>
              <span className="reason-count mono">{count}</span>
            </li>
          ))}
        </ul>
      )}
    </section>
  );
}
