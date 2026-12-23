/* lib/json5.h — read a JavaScript-literal data file as strict JSON.
 *
 * WHY. A publisher's own map page often loads its records from a file that is
 * a JavaScript object literal rather than JSON: unquoted keys, single-quoted
 * strings, a trailing comma, a comment, sometimes `var points = [...];` around
 * it. Shimane's road-information system serves its 150-odd road cameras, with
 * coordinates, as `/data/point.json5` in exactly this shape. cJSON refuses it,
 * so the row was rejected as UNPARSEABLE_JSON5 (docs/rejected-sources-batch30.
 * jpcam.tsv) while the page that reads the same file works in every browser.
 *
 * This is a TEXT rewrite, not a parser: it changes spelling and never content.
 * Every key and every value that comes out is one that went in. What it
 * rewrites:
 *   - `key:`            -> `"key":`
 *   - 'text'            -> "text"   (escapes re-spelled, an inner " escaped)
 *   - `, }` and `, ]`   -> the comma is dropped
 *   - // and block comments are dropped
 *   - `var|let|const name =` before the value, and a `;` after it, are dropped
 *   - `+1` -> `1`, `.5` -> `0.5`, `5.` -> `5.0`, `0x1F` -> `31`
 *   - NaN, Infinity, -Infinity, undefined -> null (JSON has no spelling for
 *     them; cJSON would otherwise refuse the whole document over one cell)
 * Anything else is copied byte for byte, so a body that is not a JavaScript
 * literal still fails the JSON parse that follows — a bot-wall page does not
 * become data.
 *
 * Opt in per row with `json_lenient=1` (hp_source.json_lenient). */
#ifndef JO_JSON5_H
#define JO_JSON5_H

/* malloc'd strict-JSON spelling of `in` (caller frees); NULL on out-of-memory
 * or NULL input. */
char *json5_to_json(const char *in);

#endif
