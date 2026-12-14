/**
 * Payload -> pretty text + syntax tokens for the raw-result code block.
 *
 * The server sends results.services[].data as a parsed JSON value, or as a
 * string when the service's payload was not JSON (pipeline.c). A string that
 * parses is re-printed; one that does not is shown as text, untokenised —
 * colouring prose as if it were JSON would misstate what it is.
 */

/** -> { text, language: 'json' | 'text' } or null when there is nothing. */
export function formatPayload(data) {
  if (data === undefined || data === null) return null;
  if (typeof data === 'string') {
    const t = data.trim();
    if (!t || t === 'null') return null;
    try { return { text: JSON.stringify(JSON.parse(t), null, 2), language: 'json' }; }
    catch { return { text: data, language: 'text' }; }
  }
  try { return { text: JSON.stringify(data, null, 2), language: 'json' }; }
  catch { return { text: String(data), language: 'text' }; }
}

const RE = /("(?:\\.|[^"\\])*")(\s*:)?|(-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)|(\btrue\b|\bfalse\b)|(\bnull\b)|([{}[\],:])|(\s+)|([^\s"{}[\],:]+)|([\s\S])/g;

/**
 * Tokens of pretty-printed JSON: [{ t, v }] with t in
 * key | string | number | bool | null | punct | ws | text.
 * Concatenating every v gives back the input exactly.
 */
export function tokenizeJson(text) {
  const out = [];
  const s = String(text ?? '');
  RE.lastIndex = 0;
  let m;
  while ((m = RE.exec(s)) !== null) {
    if (m[1] !== undefined) {
      if (m[2] !== undefined) { out.push({ t: 'key', v: m[1] }); out.push({ t: 'punct', v: m[2] }); }
      else out.push({ t: 'string', v: m[1] });
    } else if (m[3] !== undefined) out.push({ t: 'number', v: m[3] });
    else if (m[4] !== undefined) out.push({ t: 'bool', v: m[4] });
    else if (m[5] !== undefined) out.push({ t: 'null', v: m[5] });
    else if (m[6] !== undefined) out.push({ t: 'punct', v: m[6] });
    else if (m[7] !== undefined) out.push({ t: 'ws', v: m[7] });
    else out.push({ t: 'text', v: m[8] ?? m[9] });
  }
  return out;
}

/** Cut at `max` characters on a line boundary. -> { text, clipped, total } */
export function clipText(text, max) {
  const s = String(text ?? '');
  if (!max || s.length <= max) return { text: s, clipped: false, total: s.length };
  const nl = s.lastIndexOf('\n', max);
  return { text: s.slice(0, nl >= max * 0.5 ? nl : max), clipped: true, total: s.length };
}
