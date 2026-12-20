import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

export default defineConfig({
  plugins: [react()],
  server: {
    port: 3000,
    proxy: {
      '/api': {
        // launch.sh's web pod sets this to the server pod's $PORT.
        target: process.env.JO_API_TARGET || 'http://localhost:4000',
        // Keep the browser's Host. The server's auth-cookie guard
        // (native/core/authcookie.c ac_guard) accepts a sign-in POST when its
        // Origin is this same host or is in JO_CORS_ORIGINS. Rewriting Host to
        // the backend's 127.0.0.1:4000 made every origin "foreign", so the site
        // served on http://127.0.0.1:5173 (launch.sh's default) or a public
        // domain answered `origin_not_allowed` to social and password sign-in.
        changeOrigin: false,
        // Camera discovery fans out across ~17 external channels; cold runs
        // can take 30–60s before the SQLite cache warms. Give the proxy a
        // generous window so the browser doesn't ECONNRESET mid-request.
        timeout: 120000,
        proxyTimeout: 120000,
      },
    },
  },
  build: {
    outDir: 'dist',
    sourcemap: true,
  },
  test: {
    environment: 'jsdom',
    globals: false,
  },
});
