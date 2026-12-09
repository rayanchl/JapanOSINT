import { describe, it, expect } from 'vitest';
import { tokenizeJson, formatPayload, clipText } from '../jsonTokens.js';

describe('tokenizeJson', () => {
  it('classifies keys, strings, numbers, booleans and null', () => {
    const text = JSON.stringify({ a: 'x', n: -1.5e3, ok: true, z: null }, null, 2);
    const toks = tokenizeJson(text).filter((t) => t.t !== 'ws' && t.t !== 'punct');
    expect(toks.map((t) => `${t.t}:${t.v}`)).toEqual([
      'key:"a"', 'string:"x"', 'key:"n"', 'number:-1500', 'key:"ok"', 'bool:true', 'key:"z"', 'null:null',
    ]);
  });
  it('loses no character, even on a payload clipped mid-string', () => {
    const text = '{\n  "k": "unterminated va';
    expect(tokenizeJson(text).map((t) => t.v).join('')).toBe(text);
  });
});

describe('formatPayload', () => {
  it('re-prints JSON strings and keeps non-JSON text as text', () => {
    expect(formatPayload('{"a":1}')).toEqual({ text: '{\n  "a": 1\n}', language: 'json' });
    expect(formatPayload('plain words')).toEqual({ text: 'plain words', language: 'text' });
    expect(formatPayload({ b: [1] }).language).toBe('json');
  });
  it('treats null and empty as no payload rather than an empty block', () => {
    expect(formatPayload(null)).toBeNull();
    expect(formatPayload('  ')).toBeNull();
    expect(formatPayload('null')).toBeNull();
  });
});

describe('clipText', () => {
  it('clips on a line boundary and reports the total', () => {
    const s = 'line1\nline2\nline3';
    const c = clipText(s, 10);
    expect(c).toEqual({ text: 'line1', clipped: true, total: s.length });
    expect(clipText(s, 0).clipped).toBe(false);
  });
});
