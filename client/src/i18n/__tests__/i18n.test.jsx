import React from 'react';
import { describe, it, expect, afterEach } from 'vitest';
import { render, screen, act, cleanup } from '@testing-library/react';
import { MESSAGES } from '../messages.js';
import { translate, setLocale, useT, navText } from '../index.js';
import { CONSOLE_NAV, WORKSPACE_NAV, TAB_BAR } from '../../components/shell/navConfig.js';

afterEach(() => { cleanup(); window.localStorage.clear(); });

describe('message catalogue', () => {
  it('en and ja hold the same keys', () => {
    expect(Object.keys(MESSAGES.ja).sort()).toEqual(Object.keys(MESSAGES.en).sort());
  });
  it('keeps every {placeholder} in the translation', () => {
    for (const [k, v] of Object.entries(MESSAGES.en)) {
      const want = (v.match(/\{\w+\}/g) || []).sort();
      expect([k, (MESSAGES.ja[k].match(/\{\w+\}/g) || []).sort()]).toEqual([k, want]);
    }
  });
  it('the English nav text equals navConfig, so English rendering is unchanged', () => {
    const tt = (k, v) => translate('en', k, v);
    for (const r of [...WORKSPACE_NAV, ...CONSOLE_NAV, ...TAB_BAR]) {
      expect(navText(tt, r)).toBe(r.label);
      if (r.subtitle) expect(navText(tt, r, 'subtitle')).toBe(r.subtitle);
    }
  });
  it('fills vars, falls back to English, then to the key', () => {
    expect(translate('ja', 'map.activeCount', { n: 3 })).toBe('3 件表示中');
    expect(translate('xx', 'map.layers')).toBe('Layers');
    expect(translate('en', 'no.such.key')).toBe('no.such.key');
  });
});

function Probe() {
  const { t } = useT();
  return <span data-testid="p">{t('map.layers')}</span>;
}

describe('useT', () => {
  it('re-renders when the locale changes', () => {
    render(<Probe />);
    expect(screen.getByTestId('p').textContent).toBe('Layers');
    act(() => setLocale('ja'));
    expect(screen.getByTestId('p').textContent).toBe('レイヤー');
    act(() => setLocale('en'));
    expect(screen.getByTestId('p').textContent).toBe('Layers');
  });
});
