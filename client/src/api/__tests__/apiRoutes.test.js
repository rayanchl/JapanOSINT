// The client's API paths against the server's route table (native/core/
// routes.c): runs scripts/check-api-routes.mjs, so CI's `npx vitest run`
// fails when a client path stops matching a server route or when
// src/api/routes.generated.js is stale (npm run gen:api).
import { describe, it, expect } from 'vitest';
import { execFileSync } from 'node:child_process';
import path from 'node:path';
import { parseRoutesC, patMatch, routeFor } from '../../../scripts/apiRoutes.mjs';
import { SERVER_ROUTES } from '../routes.generated.js';

const root = path.resolve(__dirname, '../../..');

describe('server route table', () => {
  it('matches like routes.c pat_match', () => {
    expect(patMatch('/api/sources/:id', '/api/sources/x')).toBe(true);
    expect(patMatch('/api/sources/:id', '/api/sources/x/y')).toBe(false);
    expect(patMatch('/api/sources/:id', '/api/sources/')).toBe(false);
    expect(patMatch('/api/sources/:id/detail', '/api/sources/a/b/detail')).toBe(true);
    expect(patMatch('/api/cases/*', '/api/cases/1/items')).toBe(true);
  });

  it('the generated copy is the parsed table', () => {
    const rows = parseRoutesC();
    expect(SERVER_ROUTES.map((r) => r.name)).toEqual(rows.map((r) => r.name));
    expect(routeFor(rows, '/api/health')?.name).toBe('health');
    expect(routeFor(rows, '/api/no-such-route')).toBeNull();
  });

  it('every client API path is served (npm run check:api)', () => {
    const out = execFileSync(process.execPath, [path.join(root, 'scripts/check-api-routes.mjs')], { cwd: root, encoding: 'utf8' });
    expect(out).toMatch(/all served/);
  }, 30000);
});
