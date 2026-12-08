import React from 'react';

/**
 * Status lanca (docs/api.md §6): Arduino/STM32 → ESP32 → Backend.
 *
 * Sve dolazi iz GET /api/chain-status — backend računa starost poslednjeg
 * heartbeat-a (ESP32, prag 25 s) i poslednjeg eventa (STM32/Arduino, prag
 * 15 s). Arduino i STM32 se iz tih podataka ne mogu razlikovati, pa su
 * spojeni u jedan čvor.
 *
 * Boje: zeleno = čvor radi · žuto = nepoznato (nizvodno od prekida) ·
 * crveno = prvi čvor koji puca.
 */
const STATE_LABEL = { ok: 'ok', unknown: 'nepoznato', down: 'ne radi' };

const BREAK_TEXT = {
  esp32_net: 'Prekid: ESP32 ne šalje heartbeat (mreža ili napajanje)',
  stm32_link: 'Prekid: nema poruka sa STM32 (Arduino, žica PA2→GPIO5 ili STM32)',
};

function deriveStates(status) {
  if (!status) return { stm32: 'unknown', esp32: 'unknown', backend: 'unknown' };
  return {
    // stm32_link je "ok" | "silent" | "unknown"; "unknown" znači da se čvor
    // ne ocenjuje jer ESP32 ne javlja -> žuto, ne crveno.
    stm32:
      status.stm32_link === 'ok'
        ? 'ok'
        : status.first_break === 'stm32_link'
          ? 'down'
          : 'unknown',
    esp32: status.esp32_net === 'ok' ? 'ok' : 'down',
    backend: 'ok',
  };
}

function fmtAge(v) {
  if (v === null || v === undefined) return 'nikad';
  return `${Number(v).toFixed(1)} s`;
}

function Node({ state, label }) {
  return (
    <div className={`chain-node chain-node-${state}`}>
      <span className={`chain-dot chain-dot-${state}`} />
      <span className="chain-label">{label}</span>
      <span className={`chain-state chain-state-${state}`}>{STATE_LABEL[state]}</span>
    </div>
  );
}

/**
 * Props: status (odgovor /api/chain-status, null dok se ne učita) i
 * error (tekst greške ako backend ne odgovara).
 */
export default function ChainStatus({ status, error }) {
  const states = deriveStates(status);
  if (error) states.backend = 'down';

  let message;
  let tone;
  if (error) {
    message = `Prekid: backend ne odgovara (${error})`;
    tone = 'down';
  } else if (!status) {
    message = 'Učitavam status lanca…';
    tone = 'unknown';
  } else if (status.first_break) {
    message = BREAK_TEXT[status.first_break] || `Prekid: ${status.first_break}`;
    tone = 'down';
  } else {
    message = 'Lanac radi — nema prekida';
    tone = 'ok';
  }

  return (
    <section className="panel">
      <header className="panel-head">
        <h2>Status lanca</h2>
        <span className="muted mono">
          heartbeat: {status ? fmtAge(status.heartbeat_age_s) : '—'} ·
          event: {status ? fmtAge(status.event_age_s) : '—'}
        </span>
      </header>

      <div className="chain">
        <Node state={states.stm32} label="Arduino/STM32 (UART)" />
        <span className="chain-arrow" aria-hidden="true">→</span>
        <Node state={states.esp32} label="ESP32 (gateway)" />
        <span className="chain-arrow" aria-hidden="true">→</span>
        <Node state={states.backend} label="Backend (Go)" />
      </div>

      <p className={`chain-msg chain-msg-${tone}`}>{message}</p>
      <p className="muted small">
        Napomena: ako ESP32 ne može da dođe do backenda, backend vidi samo da
        heartbeat ne stiže — uzrok (mreža, napajanje, firmver) se ne može
        razlikovati.
      </p>
    </section>
  );
}
