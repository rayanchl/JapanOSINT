// .env.example is copied to three readers: the binary's own parser, `docker run
// --env-file` and systemd's EnvironmentFile. The last two keep everything after
// the `=`, so `KEY=   # what it is` made an unset API key read as set to its own
// description, and its sources called upstream with it instead of reporting
// "needs credential".
import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';

const lines = readFileSync(resolve(process.cwd(), '../.env.example'), 'utf8').split(/\r?\n/);
const settings = lines.map((l, i) => [i + 1, l]).filter(([, l]) => l.trim() && !l.startsWith('#'));

describe('.env.example', () => {
  it('has only KEY=value lines besides comments and blanks', () => {
    expect(settings.length).toBeGreaterThan(50);
    expect(settings.filter(([, l]) => !/^[A-Z][A-Z0-9_]*=/.test(l))).toEqual([]);
  });
  it('has no comment or trailing blank after a value', () => {
    expect(settings.filter(([, l]) => /=\s*#|\s#|\s$/.test(l))).toEqual([]);
  });
  it('sets each variable once', () => {
    const keys = settings.map(([, l]) => l.split('=')[0]);
    expect(keys.filter((k, i) => keys.indexOf(k) !== i)).toEqual([]);
  });
  it('leaves JO_BIND unset, so the Docker image keeps its own 0.0.0.0', () => {
    expect(settings.filter(([, l]) => l.startsWith('JO_BIND='))).toEqual([]);
  });
});
