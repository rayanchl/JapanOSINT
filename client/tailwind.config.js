/** @type {import('tailwindcss').Config} */
export default {
  content: ['./index.html', './src/**/*.{js,jsx}'],
  darkMode: 'class',
  theme: {
    extend: {
      colors: {
        osint: {
          bg: 'rgb(var(--osint-bg) / <alpha-value>)',
          surface: 'rgb(var(--osint-surface) / <alpha-value>)',
          panel: 'rgb(var(--osint-panel) / <alpha-value>)',
          border: 'rgb(var(--osint-border) / <alpha-value>)',
          'border-bright': 'rgb(var(--osint-border-bright) / <alpha-value>)',
          text: 'rgb(var(--osint-text) / <alpha-value>)',
          muted: 'rgb(var(--osint-text-muted) / <alpha-value>)',
        },
        accent: 'rgb(var(--accent) / <alpha-value>)',
        'accent-alt': 'rgb(var(--accent-alt) / <alpha-value>)',
        neon: {
          cyan: 'rgb(var(--neon-cyan-rgb) / <alpha-value>)',
          green: 'rgb(var(--neon-green-rgb) / <alpha-value>)',
          blue: '#3b82f6',
          purple: '#a855f7',
          orange: '#ff8c00',
          red: 'rgb(var(--neon-red-rgb) / <alpha-value>)',
          yellow: '#ffd600',
          pink: '#f06292',
        },
        // Search skin channels (index.css [data-skin='search']).
        search: {
          card: 'rgb(var(--search-card) / <alpha-value>)',
          strip: 'rgb(var(--search-strip) / <alpha-value>)',
          hover: 'rgb(var(--search-hover) / <alpha-value>)',
          block: 'rgb(var(--search-block) / <alpha-value>)',
          'code-bg': 'rgb(var(--search-code-bg) / <alpha-value>)',
          'code-fg': 'rgb(var(--search-code-fg) / <alpha-value>)',
          ring: 'rgb(var(--search-ring) / <alpha-value>)',
          'tile-hover': 'rgb(var(--search-tile-hover) / <alpha-value>)',
          load: 'rgb(var(--search-load-fg) / <alpha-value>)',
          'load-2': 'rgb(var(--search-load-fg2) / <alpha-value>)',
          subtitle: 'rgb(var(--search-subtitle) / <alpha-value>)',
          // The site's one orange (--accent: #ffb347 dark, #c47000 light);
          // Search never defines an orange of its own.
          accent: 'rgb(var(--accent) / <alpha-value>)',
          deep: 'rgb(var(--accent) / <alpha-value>)',
        },
        // A filled control: the accent with dark text (white on amber is
        // under 2:1; #1a1207 is 6:1 on #c47000 and 12:1 on #ffb347).
        'search-fill': 'rgb(var(--accent) / <alpha-value>)',
        'search-fill-hover': 'rgb(var(--accent) / 0.85)',
        'search-on-fill': '#1a1207',
        status: {
          online: 'rgb(var(--neon-green-rgb) / <alpha-value>)',
          degraded: '#ffb74d',
          offline: 'rgb(var(--neon-red-rgb) / <alpha-value>)',
          pending: '#9ca3af',
        },
      },
      // One control height for every input, select, button and segmented
      // control on a toolbar (`h-control`); `h-control-sm` for dense rows.
      // Values live in index.css (--control-h) so CSS-only surfaces share them.
      height: {
        control: 'var(--control-h)',
        'control-sm': 'var(--control-h-sm)',
        'control-lg': 'var(--control-h-lg)',
      },
      width: {
        control: 'var(--control-h)',
        'control-sm': 'var(--control-h-sm)',
        'control-lg': 'var(--control-h-lg)',
      },
      minHeight: {
        control: 'var(--control-h)',
        'control-sm': 'var(--control-h-sm)',
        'control-lg': 'var(--control-h-lg)',
      },
      // Radius scale = iOS `Radius` (Theme.swift): control 6, card 10, sheet 14.
      borderRadius: {
        control: '6px',
        card: '10px',
        sheet: '14px',
      },
      // Type ramp = iOS `Typography` (h1 / h2, 11px caption floor).
      fontSize: {
        'page-title': ['1.375rem', { lineHeight: '1.75rem', fontWeight: '700', letterSpacing: '-0.01em' }],
        'section-title': ['0.875rem', { lineHeight: '1.25rem', fontWeight: '600' }],
        caption: ['0.6875rem', { lineHeight: '1rem' }],
      },
      // Every page body shares one measure, so the title never jumps sideways
      // when moving between pages.
      maxWidth: {
        page: '72rem',
      },
      fontFamily: {
        mono: ['"JetBrains Mono"', '"Fira Code"', 'monospace'],
        sans: ['"Inter"', 'system-ui', 'sans-serif'],
        serif: ['var(--search-serif)', 'ui-serif', 'Georgia', 'serif'],
      },
      boxShadow: {
        'search-card': 'var(--search-card-shadow)',
        'search-pop': '0 25px 50px -12px rgba(0, 0, 0, 0.25)',
        'search-popover': '0 10px 25px rgba(0, 0, 0, 0.15)',
        'search-ring': '0 0 0 4px rgba(249, 115, 22, 0.20)',
        'neon-cyan': '0 0 8px rgba(0, 240, 255, 0.4), 0 0 20px rgba(0, 240, 255, 0.1)',
        'neon-green': '0 0 8px rgba(0, 255, 136, 0.4), 0 0 20px rgba(0, 255, 136, 0.1)',
        'neon-red': '0 0 8px rgba(255, 68, 68, 0.4), 0 0 20px rgba(255, 68, 68, 0.1)',
      },
      animation: {
        'pulse-slow': 'pulse 3s cubic-bezier(0.4, 0, 0.6, 1) infinite',
        'glow': 'glow 2s ease-in-out infinite alternate',
      },
      keyframes: {
        glow: {
          '0%': { boxShadow: '0 0 5px rgba(0, 240, 255, 0.2)' },
          '100%': { boxShadow: '0 0 15px rgba(0, 240, 255, 0.6)' },
        },
      },
    },
  },
  plugins: [
    // `light:` variant: the theme is a data attribute on <html>, not a class,
    // so raw palette colours (entity-type chips) can still darken on white.
    ({ addVariant }) => { addVariant('light', ':root[data-theme="light"] &'); },
  ],
};
