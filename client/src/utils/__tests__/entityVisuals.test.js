import { describe, it, expect } from 'vitest';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { entityVisual, PROMPT_ENTITY_TYPES, ENTITY_TYPES, ENTITY_TYPE_ALIASES } from '../entityVisuals.js';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '../../../..');

describe('entity type icons', () => {
  it('gives every type the analysis prompt can emit its own icon', () => {
    for (const t of PROMPT_ENTITY_TYPES) {
      const v = entityVisual(t);
      expect(v.known, t).toBe(true);
      expect(typeof v.icon, t).toBe('function');
      expect(v.sf, t).toMatch(/^[a-z0-9.]+$/);
    }
  });

  it('matches the prompt taxonomy in native/core/prompts.c', () => {
    const src = readFileSync(path.join(repo, 'native/core/prompts.c'), 'utf8');
    const block = src.slice(src.indexOf('ENTITY_TYPES_PROMPT ='), src.indexOf('/* ── prompt_analysis'));
    const types = [...block.matchAll(/"- [A-Z]+: ([^\\"]+)\\n"/g)].flatMap((m) => m[1].split(',').map((s) => s.trim()));
    expect(types.length).toBeGreaterThan(40);
    expect([...types].sort()).toEqual([...PROMPT_ENTITY_TYPES].sort());
  });

  it('resolves aliases and is case-insensitive', () => {
    expect(entityVisual('PERSON_NAME').label).toBe('Person');
    expect(entityVisual('Organization').label).toBe('Company');
    expect(entityVisual('coords').sf).toBe('mappin.and.ellipse');
    expect(entityVisual('nonsense')).toMatchObject({ known: false, label: 'nonsense', sf: 'tag' });
  });

  it('draws the same symbol as the iOS app for every type (EntityTypeIcons.swift)', () => {
    const swift = readFileSync(path.join(repo, 'ios/JapanOsintApp/Search/EntityTypeIcons.swift'), 'utf8');
    const table = swift.slice(swift.indexOf('entityTypeSymbols'), swift.indexOf('entityTypeAliases'));
    const ios = Object.fromEntries([...table.matchAll(/"([a-z_]+)":\s*"([a-z0-9.]+)"/g)].map((m) => [m[1], m[2]]));
    for (const t of ENTITY_TYPES) expect(ios[t], `iOS symbol for ${t}`).toBe(entityVisual(t).sf);
    expect(Object.keys(ios).sort()).toEqual([...ENTITY_TYPES].sort());
    const aliasBlock = swift.slice(swift.indexOf('entityTypeAliases'));
    const iosAliases = Object.fromEntries([...aliasBlock.matchAll(/"([a-z_]+)":\s*"([a-z_]+)"/g)].map((m) => [m[1], m[2]]));
    expect(iosAliases).toEqual(ENTITY_TYPE_ALIASES);
  });
});
