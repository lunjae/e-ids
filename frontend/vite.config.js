import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

// Dev proxy: React (5173) -> Go backend (8080).
// docs/api.md: REST /api/* i WebSocket /ws.
export default defineConfig({
  plugins: [react()],
  server: {
    port: 5173,
    proxy: {
      '/api': {
        target: process.env.EIDS_BACKEND || 'http://localhost:8080',
        changeOrigin: true,
      },
      '/ws': {
        target: process.env.EIDS_BACKEND || 'http://localhost:8080',
        ws: true,
        changeOrigin: true,
      },
    },
  },
});
