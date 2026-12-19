// Verify that every API path the client spells matches a server route in
// native/core/routes.c (read live, not from the generated copy), and that
// src/api/routes.generated.js is current.
//
// A path is collected from any string or template literal in src/ (tests
// excluded) that starts with /api/. In a template, `${...}` after a '/'
// stands for one path segment; `${...}` glued to a word (`/api/x${qs}`) is a
// query or suffix and is dropped. The query string is ignored.
import { readFileSync, readdirSync, statSync } from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { CLIENT_ROOT, parseRoutesC, routeFor } from './apiRoutes.mjs';

// Paths the client calls ahead of their server row, each with its reason.
// The check fails once such a path IS served, so the entry gets removed.
const PENDING = new Map([]);

function walk(dir, out = []) {
  for (const name of readdirSync(dir)) {
    const p = path.join(dir, name);
    if (statSync(p).isDirectory()) {
      if (name === '__tests__' || name === 'node_modules') continue;
      walk(p, out);
    } else if (/\.(jsx?|mjs)$/.test(name) && !/\.test\./.test(name) && !name.endsWith('.generated.js')) out.push(p);
  }
  return out;
}

export function normalise(raw) {
  let s = raw;
  s = s.replace(/([^/])\$\{[^}]*\}/g, '$1');          // glued to a word: query/suffix
  s = s.replace(/\$\{[^}]*\}/g, 'X');                  // after '/': one segment
  s = s.split('?')[0].split('#')[0];
  if (s.length > 1 && s.endsWith('/')) s = s.slice(0, -1);
  return s;
}

// A computed segment ('X') may stand for a literal segment of a route too:
// `/api/admin/station-merges/${id}/${approve ? 'approve' : 'reject'}`.
function looseServed(rows, p) {
  const ps = p.split('/');
  return rows.some((r) => {
    const prefix = r.pattern.endsWith('*');
    const rs = r.pattern.replace(/\*$/, '').split('/');
    if (prefix ? ps.length < rs.length - 1 : ps.length !== rs.length) return false;
    return rs.every((seg, i) => (prefix && i === rs.length - 1 && seg === '') || seg.startsWith(':') || ps[i] === 'X' || ps[i] === seg);
  });
}

export function collect(files) {
  const found = new Map();
  const re = /(['"`])(\/api\/(?:[^'"`\\$]|\$\{[^}]*\})*)\1?/g;
  for (const f of files) {
    const src = readFileSync(f, 'utf8');
    let m;
    while ((m = re.exec(src))) {
      // A prefix test ('/api/auth/') or a placeholder in prose is not a call.
      if (m[1] !== '`' && m[2].endsWith('/')) continue;
      if (/\.\.\.|…|\*/.test(m[2])) continue;
      const p = normalise(m[2]);
      const line = src.slice(0, m.index).split('\n').length;
      if (!found.has(p)) found.set(p, []);
      found.get(p).push(`${path.relative(CLIENT_ROOT, f)}:${line}`);
    }
  }
  return found;
}

const rows = parseRoutesC();
const found = collect(walk(path.join(CLIENT_ROOT, 'src')));
const unmatched = [];
const nowServed = [];
for (const [p, where] of found) {
  const served = routeFor(rows, p);
  if (PENDING.has(p)) { if (served && served.name !== 'entity') nowServed.push(p); continue; }
  if (!served && !looseServed(rows, p)) unmatched.push([p, where]);
}
let failed = false;
if (unmatched.length) {
  failed = true;
  console.error(`${unmatched.length} client API path(s) match no server route in native/core/routes.c:`);
  for (const [p, w] of unmatched) console.error(`  ${p}    (${w.slice(0, 3).join(', ')}${w.length > 3 ? ', …' : ''})`);
}
if (nowServed.length) {
  failed = true;
  console.error('Served now, remove from PENDING in scripts/check-api-routes.mjs:', nowServed.join(', '));
}
try {
  execFileSync(process.execPath, [path.join(CLIENT_ROOT, 'scripts/gen-api-routes.mjs'), '--check'], { stdio: 'inherit' });
} catch { failed = true; }
if (failed) process.exit(1);
console.log(`${found.size} client API paths, all served by the ${rows.length} rows of routes.c (${PENDING.size} pending listed)`);
