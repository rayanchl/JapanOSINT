import { it, expect, afterEach, vi } from 'vitest';
import { render, screen, fireEvent, cleanup } from '@testing-library/react';
import { ChipList } from '../CameraDiscoveryThread.jsx';

afterEach(cleanup);
const options = Array.from({ length: 15 }, (_, i) => [`city${i}`, 15 - i]);

it('states how many values are not shown, shows them on request, and keeps an active one visible', () => {
  render(<ChipList options={options} active={new Set(['city14'])} onToggle={vi.fn()} maxLabel={16} />);
  expect(screen.queryByText('city12')).toBeNull();
  expect(screen.getByText('city14')).toBeTruthy();
  fireEvent.click(screen.getByText('+2 more'));
  expect(screen.getByText('city12')).toBeTruthy();
});
