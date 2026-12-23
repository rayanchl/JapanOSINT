import { describe, it, expect, afterEach } from 'vitest';
import { render, screen, cleanup } from '@testing-library/react';
import React from 'react';
import { SwapFold } from '../Fold.jsx';

afterEach(cleanup);

describe('SwapFold (one height container for two swapping bodies)', () => {
  it('keeps one clipped container whose measured box contains child margins', () => {
    const { container, rerender } = render(<SwapFold swapKey="a"><p>first body</p></SwapFold>);
    const outer = container.firstChild;
    expect(outer.style.overflow).toBe('hidden');
    // the measured wrapper is a flow-root, so a child's margin cannot collapse out of it
    expect(outer.firstChild.style.display).toBe('flow-root');
    rerender(<SwapFold swapKey="b"><p>second body</p></SwapFold>);
    expect(screen.getByText('second body')).toBeTruthy();
    // still exactly one container: the swap never stacks two folds side by side
    expect(container.childNodes.length).toBe(1);
    expect(container.firstChild).toBe(outer);
  });
});
