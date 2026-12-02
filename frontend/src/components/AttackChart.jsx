import React from 'react';

/**
 * AttackChart — vizuelni prikaz slojeva zaštite (docs/test-plan.md §4:
 * "poređenje slojeva zaštite"). Bez spoljnih zavisnosti: čisti SVG.
 *
 * Prikazuje broj odbijanja po sloju (integrity / sequence / rate /
 * identity / authenticity) iz `by_reason` + prihvaćene poruke.
 */
const LAYERS = [
  { key: 'integrity', label: 'CRC/format', reasons: ['crc', 'malformed'], color: '#4f9cff' },
  { key: 'sequence', label: 'SEQ/replay', reasons: ['replay'], color: '#f2c14e' },
  { key: 'rate', label: 'Rate limit', reasons: ['rate_limit'], color: '#f28b50' },
  { key: 'identity', label: 'ID', reasons: ['unknown_id'], color: '#b48ead' },
  { key: 'authenticity', label: 'HMAC/auth', reasons: ['auth'], color: '#e06c75' },
];

export default function AttackChart({ stats }) {
  const byReason = (stats && stats.by_reason) || {};
  const accepted = (stats && stats.accepted) || 0;

  const data = LAYERS.map((l) => ({
    ...l,
    count: l.reasons.reduce((sum, r) => sum + (byReason[r] || 0), 0),
  }));

  const max = Math.max(1, ...data.map((d) => d.count), accepted);
  const width = 640;
  const height = 240;
  const pad = { top: 16, right: 16, bottom: 48, left: 40 };
  const plotW = width - pad.left - pad.right;
  const plotH = height - pad.top - pad.bottom;
  const bars = [...data, { key: 'accept', label: 'accepted', count: accepted, color: '#98c379' }];
  const barW = plotW / bars.length - 12;

  return (
    <section className="panel">
      <header className="panel-head">
        <h2>Slojevi zaštite</h2>
        <span className="muted">broj događaja po sloju koji je odbacio poruku</span>
      </header>

      <svg
        viewBox={`0 0 ${width} ${height}`}
        className="chart"
        role="img"
        aria-label="Bar chart: broj događaja po sloju zaštite"
      >
        {[0, 0.25, 0.5, 0.75, 1].map((t) => {
          const y = pad.top + plotH - t * plotH;
          return (
            <g key={t}>
              <line x1={pad.left} y1={y} x2={width - pad.right} y2={y} className="grid" />
              <text x={pad.left - 6} y={y + 4} className="axis" textAnchor="end">
                {Math.round(t * max)}
              </text>
            </g>
          );
        })}

        {bars.map((b, i) => {
          const h = (b.count / max) * plotH;
          const x = pad.left + i * (plotW / bars.length) + 6;
          const y = pad.top + plotH - h;
          return (
            <g key={b.key}>
              <rect x={x} y={y} width={barW} height={h} fill={b.color} rx="3">
                <title>{`${b.label}: ${b.count}`}</title>
              </rect>
              <text x={x + barW / 2} y={y - 5} className="bar-value" textAnchor="middle">
                {b.count}
              </text>
              <text x={x + barW / 2} y={height - pad.bottom + 18} className="axis" textAnchor="middle">
                {b.label}
              </text>
            </g>
          );
        })}

        <line
          x1={pad.left}
          y1={pad.top + plotH}
          x2={width - pad.right}
          y2={pad.top + plotH}
          className="axis-line"
        />
      </svg>

      <p className="muted small">
        auth sloj raste isključivo kad neko pokuša da zaobiđe STM32 (MAC ne prolazi) —
        to je metrika <code>spoofed</code> iz <code>GET /api/stats</code>.
      </p>
    </section>
  );
}
