import { defineConfig } from 'vite';

export default defineConfig({
  // Relative paths, so the site works at any address, including
  // username.github.io/perigee.
  base: './',
  build: { target: 'es2022', chunkSizeWarningLimit: 700 },
  worker: { format: 'es' },
});
