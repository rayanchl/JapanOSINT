import { it, expect, afterEach } from 'vitest';
import { render, cleanup } from '@testing-library/react';
import QuakeCard from './QuakeCard.jsx';

afterEach(cleanup);
const quake = { id: 'us1', kind: 'usgs', place: 'Off Miyagi', mag: 5, depthKm: 40, time: 0 };
const hrefs = (c) => [...c.querySelectorAll('a')].map((a) => a.getAttribute('href'));

it('links an http(s) event page only; a USGS event falls back to its own page', () => {
  expect(hrefs(render(<QuakeCard quake={{ ...quake, url: 'https://example.org/e' }} />).container)).toContain('https://example.org/e');
  cleanup();
  const bad = hrefs(render(<QuakeCard quake={{ ...quake, url: 'javascript:alert(1)' }} />).container);
  expect(bad).toEqual(['https://earthquake.usgs.gov/earthquakes/eventpage/us1']);
});
