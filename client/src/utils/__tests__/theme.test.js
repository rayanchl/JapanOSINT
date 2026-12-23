// The theme has ONE state: the document attribute. Whoever writes it (the
// sidebar toggle, Settings, another tab) and whoever reads it (the shell, the
// Settings segmented control) must agree, and a switch must survive a reload.
import { describe, it, expect, beforeEach } from 'vitest';
import { renderHook, act, waitFor } from '@testing-library/react';
import { getTheme, setTheme, toggleTheme, useThemeValue, THEME_KEY } from '../theme.js';

beforeEach(() => {
  document.documentElement.removeAttribute('data-theme');
  document.documentElement.style.colorScheme = '';
  window.localStorage.clear();
});

describe('theme store', () => {
  it('toggles between dark and light, and writes attribute, storage and colour-scheme', () => {
    setTheme('dark');
    expect(getTheme()).toBe('dark');
    toggleTheme();
    expect(getTheme()).toBe('light');
    expect(document.documentElement.getAttribute('data-theme')).toBe('light');
    expect(window.localStorage.getItem(THEME_KEY)).toBe('light');
    expect(document.documentElement.style.colorScheme).toBe('light');
    toggleTheme();
    expect(getTheme()).toBe('dark');
  });

  it('ignores a value that is not a theme', () => {
    setTheme('dark');
    setTheme('purple');
    expect(getTheme()).toBe('dark');
  });

  it('every reader sees a switch made by any writer', async () => {
    setTheme('dark');
    const a = renderHook(() => useThemeValue());
    const b = renderHook(() => useThemeValue());
    act(() => { toggleTheme(); });
    expect(a.result.current).toBe('light');
    expect(b.result.current).toBe('light');
    // a direct write to the attribute (nothing went through setTheme) is seen too
    await act(async () => { document.documentElement.setAttribute('data-theme', 'dark'); await Promise.resolve(); });
    await waitFor(() => expect(a.result.current).toBe('dark'));
  });

  it('starts from the stored theme when the document has none', () => {
    window.localStorage.setItem(THEME_KEY, 'light');
    expect(getTheme()).toBe('light');
  });
});
