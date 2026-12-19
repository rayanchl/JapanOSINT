/* lib/utf8.h — the one bounded UTF-8 decoder.
 *
 * Four hand-rolled copies of this existed (core/fts.c, core/translate.c,
 * core/station_clusterer.c, core/entitystore.c) and three of them read past
 * the end of the buffer: they trusted the lead byte's declared length and
 * indexed s[1..3] without checking those bytes exist. On an exactly-sized
 * heap string ending in a truncated sequence ("...\xF0") that is a read of up
 * to three bytes past the allocation, and the reported advance of 4 then
 * steps the caller's loop OVER the NUL terminator and off into the heap.
 *
 * It is remotely reachable: POST /api/alerts with {"q":"…\xF0"} lands in
 * alert_eval.c's fts_segment() -> fts_has_japanese() on a heap string sized
 * to the attacker's bytes. entitystore.c's copy was the one written
 * correctly; this is that logic, shared, so there is nothing left to drift.
 */
#ifndef JO_UTF8_H
#define JO_UTF8_H

/* Decode one codepoint from the NUL-terminated string `s`. *adv receives the
 * bytes consumed — ALWAYS >= 1, so no caller can spin, and never more than
 * the sequence actually present, so no caller can step over the terminator.
 *
 * A truncated or malformed sequence yields the raw lead BYTE with *adv = 1:
 * best effort, matching what the copies did on their malformed path, and the
 * only choice that cannot read unallocated memory.
 *
 * A well-framed sequence that is not a valid scalar value — an overlong form
 * (\xC0\x80 is U+0000 written two ways), a UTF-16 surrogate, or anything past
 * U+10FFFF — yields U+FFFD with *adv = 1, so the caller's loop steps byte by
 * byte through the hostile bytes. They used to be "decoded as written", which
 * let jpnorm_fold turn "abc\xC0\x80zzz" into a string holding an embedded NUL
 * ("abc<hostile>zzz" then collided with "abc" in every C-string consumer) and
 * emit surrogates as invalid UTF-8. U+FFFD is in no script range any caller
 * classifies by, which is the property the old comment relied on. */
static inline unsigned utf8_decode(const unsigned char *s, int *adv) {
  unsigned c = s[0], cp, need;
  if (c < 0x80)                { *adv = 1; return c; }
  else if ((c & 0xE0) == 0xC0) { need = 1; cp = c & 0x1Fu; }
  else if ((c & 0xF0) == 0xE0) { need = 2; cp = c & 0x0Fu; }
  else if ((c & 0xF8) == 0xF0) { need = 3; cp = c & 0x07u; }
  else                         { *adv = 1; return c; }  /* stray continuation */
  /* s[i] is only read once s[i-1] proved to be a continuation byte, and the
   * NUL terminator is not one — so this cannot walk off the allocation. */
  for (unsigned i = 1; i <= need; i++) {
    if ((s[i] & 0xC0) != 0x80) { *adv = 1; return c; }
    cp = (cp << 6) | (s[i] & 0x3Fu);
  }
  if ((need == 1 && cp < 0x80) || (need == 2 && cp < 0x800) ||
      (need == 3 && cp < 0x10000) || cp > 0x10FFFFu ||
      (cp >= 0xD800u && cp <= 0xDFFFu)) {
    *adv = 1;
    return 0xFFFDu;
  }
  *adv = (int)need + 1;
  return cp;
}

/* The length of the first `n` bytes of `s` with a trailing INCOMPLETE UTF-8
 * sequence removed: what a byte-bounded copy may keep without cutting a
 * character in half. A complete last character (or ASCII) keeps n. */
static inline unsigned long utf8_complete_len(const char *s, unsigned long n) {
  if (!s || n == 0) return n;
  unsigned long i = n;
  int back = 0;
  while (i > 0 && back < 4 && (((unsigned char)s[i - 1]) & 0xC0) == 0x80) { i--; back++; }
  if (i == 0) return n;                       /* only continuation bytes: leave it */
  unsigned char lead = (unsigned char)s[i - 1];
  unsigned need = lead < 0x80 ? 0 : (lead & 0xE0) == 0xC0 ? 1
                : (lead & 0xF0) == 0xE0 ? 2 : (lead & 0xF8) == 0xF0 ? 3 : 0;
  if (lead < 0x80) return n;                  /* ASCII last: stray tail kept as is */
  return (unsigned)back < need ? i - 1 : n;
}

#endif
