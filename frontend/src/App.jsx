import React, { useCallback, useEffect, useRef, useState } from 'react';

import { fetchChainStatus, fetchEvents, fetchStats } from './api/client.js';
import { connectEvents } from './api/ws.js';
import EventLog from './components/EventLog.jsx';
import StatsPanel from './components/StatsPanel.jsx';
import AttackChart from './components/AttackChart.jsx';
import ChainStatus from './components/ChainStatus.jsx';

const DEFAULT_FILTERS = { limit: 50, status: '', reason: '' };
const CHAIN_POLL_MS = 2000;

function matches(ev, filters) {
  if (filters.status && ev.status !== filters.status) return false;
  if (filters.reason && ev.reason !== filters.reason) return false;
  return true;
}

export default function App() {
  const [events, setEvents] = useState([]);
  const [stats, setStats] = useState(null);
  const [filters, setFilters] = useState(DEFAULT_FILTERS);
  const [loading, setLoading] = useState(true);
  const [error, setError] = useState('');
  const [wsStatus, setWsStatus] = useState('connecting');
  const [chain, setChain] = useState(null);
  const [chainError, setChainError] = useState('');

  const filtersRef = useRef(filters);
  filtersRef.current = filters;

  const loadEvents = useCallback(async (f) => {
    setLoading(true);
    try {
      const data = await fetchEvents(f);
      setEvents(data.events || []);
      setError('');
    } catch (e) {
      setError(`Greška pri čitanju /api/events: ${e.message}`);
    } finally {
      setLoading(false);
    }
  }, []);

  const loadStats = useCallback(async () => {
    try {
      setStats(await fetchStats());
    } catch (e) {
      setError(`Greška pri čitanju /api/stats: ${e.message}`);
    }
  }, []);

  // status lanca: osvežava se na 2s (docs/api.md §6)
  const loadChain = useCallback(async () => {
    try {
      setChain(await fetchChainStatus());
      setChainError('');
    } catch (e) {
      setChain(null);
      setChainError(e.message);
    }
  }, []);

  // početno učitavanje + periodični refresh statistike (docs/api.md §4)
  useEffect(() => {
    loadEvents(DEFAULT_FILTERS);
    loadStats();
    const id = setInterval(loadStats, 5000);
    return () => clearInterval(id);
  }, [loadEvents, loadStats]);

  useEffect(() => {
    loadChain();
    const id = setInterval(loadChain, CHAIN_POLL_MS);
    return () => clearInterval(id);
  }, [loadChain]);

  // promena filtera -> ponovno čitanje
  useEffect(() => {
    loadEvents(filters);
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [filters]);

  // WebSocket push (docs/api.md §5)
  useEffect(() => {
    const conn = connectEvents({
      onStatus: setWsStatus,
      onEvent: (ev) => {
        if (!ev || typeof ev !== 'object') return;
        setEvents((prev) => {
          if (prev.some((e) => e.event_id === ev.event_id)) return prev;
          const next = [ev, ...prev];
          return next.slice(0, filtersRef.current.limit);
        });
        // novi događaj menja brojače
        setStats((prev) => {
          if (!prev) return prev;
          const byReason = { ...(prev.by_reason || {}) };
          if (ev.status === 'reject' && ev.reason) {
            byReason[ev.reason] = (byReason[ev.reason] || 0) + 1;
          }
          return {
            ...prev,
            accepted: prev.accepted + (ev.status === 'accept' ? 1 : 0),
            rejected: prev.rejected + (ev.status === 'reject' ? 1 : 0),
            spoofed: prev.spoofed + (ev.reason === 'auth' ? 1 : 0),
            by_reason: byReason,
            last_event_at: ev.received_at || prev.last_event_at,
          };
        });
      },
    });
    return () => conn.close();
  }, []);

  return (
    <div className="app">
      <header className="app-head">
        <h1>E-IDS <span className="sub">Embedded Intrusion Detection System</span></h1>
        <span className="muted">
          Arduino → STM32 → ESP32 → Go → React · {events.length} događaja učitano
        </span>
      </header>

      <ChainStatus status={chain} error={chainError} />

      <div className="grid">
        <StatsPanel stats={stats} />
        <AttackChart stats={stats} />
      </div>

      <EventLog
        events={events}
        loading={loading}
        error={error}
        filters={filters}
        onFiltersChange={setFilters}
        wsStatus={wsStatus}
      />

      <footer className="app-foot muted small">
        API ugovor: <code>docs/api.md</code> · protokol: <code>shared/protocol/</code> ·
        metrike: <code>spoofed</code> = pokušaj zaobilaženja STM32 (reason=auth)
      </footer>
    </div>
  );
}
