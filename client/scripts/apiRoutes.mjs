// Shared by gen-api-routes.mjs and check-api-routes.mjs: read the server's
// route table (native/core/routes.c, read-only) and match a path against it
// with the same semantics as routes.c pat_match():
//   - a final `:param` is exactly ONE non-empty segment;
//   - `:param/tail` matches any URI ending in `/tail` after the literal prefix;
//   - a trailing `*` is a prefix match.
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const here = path.dirname(fileURLToPath(import.meta.url));
export const CLIENT_ROOT = path.resolve(here, '..');
export const ROUTES_C = path.resolve(CLIENT_ROOT, '../native/core/routes.c');

const METHOD_BITS = { RM_GET: 'GET', RM_POST: 'POST', RM_PUT: 'PUT', RM_PATCH: 'PATCH', RM_DELETE: 'DELETE', RM_HEAD: 'HEAD' };
const METHOD_MACROS = { M_RW: ['PUT', 'POST'], M_WR: ['PUT', 'POST', 'DELETE'] };

function methodsOf(expr) {
  const out = new Set();
  for (const tok of expr.split('|').map((s) => s.trim()).filter(Boolean)) {
    if (tok === 'RM_ANY') return ['ANY'];
    if (METHOD_BITS[tok]) out.add(METHOD_BITS[tok]);
    else if (METHOD_MACROS[tok]) METHOD_MACROS[tok].forEach((m) => out.add(m));
    else throw new Error(`routes.c: unknown method token ${tok}`);
  }
  return [...out];
}

/** C source with comments blanked out; string literals are kept intact
 *  (a pattern like "/api/stories/*" holds a comment opener). */
function stripComments(s) {
  let out = '';
  for (let i = 0; i < s.length; i++) {
    const c = s[i];
    if (c === '"') {
      let j = i + 1;
      while (j < s.length && s[j] !== '"') j += s[j] === '\\' ? 2 : 1;
      out += s.slice(i, j + 1); i = j;
    } else if (c === '/' && s[i + 1] === '*') {
      const j = s.indexOf('*/', i + 2);
      i = j < 0 ? s.length : j + 1; out += ' ';
    } else if (c === '/' && s[i + 1] === '/') {
      const j = s.indexOf('\n', i);
      i = j < 0 ? s.length : j - 1;
    } else out += c;
  }
  return out;
}

/** Parse the ROUTES[] table. Throws when a row cannot be read. */
export function parseRoutesC(src = readFileSync(ROUTES_C, 'utf8')) {
  const start = src.indexOf('static const route_row ROUTES[]');
  if (start < 0) throw new Error('routes.c: ROUTES[] table not found');
  const end = src.indexOf('};', start);
  // Drop comments so a commented-out row is not read as served.
  const body = stripComments(src.slice(start, end));
  const rows = [];
  const re = /\bRD?\(\s*([A-Z_ |()]+?)\s*,\s*"([^"]+)"\s*,\s*(RG_[A-Z_]+)\s*,\s*(RR_[A-Z]+)\s*,\s*([A-Z_0-9 |]+?)\s*,\s*"([^"]+)"/g;
  let m;
  while ((m = re.exec(body))) {
    rows.push({
      methods: methodsOf(m[1].replace(/[()]/g, '')),
      pattern: m[2],
      gate: m[3].replace(/^RG_/, '').toLowerCase(),
      worker: m[4] === 'RR_WORKER',
      strict: /RF_STRICT/.test(m[5]),
      name: m[6],
    });
  }
  const opened = (body.match(/\bRD?\(/g) || []).length;
  if (opened !== rows.length) throw new Error(`routes.c: read ${rows.length} of ${opened} rows; the row shape changed`);
  return rows;
}

export function patMatch(pat, u) {
  let pl = pat.length;
  const prefix = pl > 0 && pat[pl - 1] === '*';
  if (prefix) pl--;
  let pi = 0; let ui = 0;
  while (pi < pl) {
    if (pat[pi] === ':') {
      let pj = pi + 1;
      while (pj < pl && pat[pj] !== '/') pj++;
      if (pj === pl) {
        let uj = ui;
        while (uj < u.length && u[uj] !== '/') uj++;
        if (uj === ui) return false;
        ui = uj; pi = pj;
      } else {
        const tail = pat.slice(pj, pl);
        if (u.length < ui + 1 + tail.length) return false;
        return u.endsWith(tail);
      }
    } else {
      if (ui >= u.length || u[ui] !== pat[pi]) return false;
      pi++; ui++;
    }
  }
  return prefix ? true : ui === u.length;
}

/** First row that serves `u` (order matters, as on the server), or null. */
export function routeFor(rows, u) {
  return rows.find((r) => patMatch(r.pattern, u)) || null;
}
