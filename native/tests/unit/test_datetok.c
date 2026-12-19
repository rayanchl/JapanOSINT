/* tests/unit/test_datetok.c — the {date…} / {ago:N} tokens in lib/datetok.c.
 * No network, no database, a fixed clock.
 *
 * WHAT IS BEING PROTECTED.
 *   1. The spellings rows use render as they always did ({date}, {date-1d},
 *      {date-1m:%Y%m}, {date:%Y%m%d:-2}, {date:@s}).
 *   2. A format ending in ":<digits>" keeps it: only a SIGNED tail is a day
 *      offset, so {date:%Y-%m-%dT00:00:00} is not cut to "…T00:00".
 *   3. A shift too long to be a real one is left verbatim, never overflowed.
 *   4. "{date" at the end of a string is not a token.
 *   5. An UNTERMINATED token does not swallow the next token's brace.
 *   6. {ago:N} never renders a date before 1970.
 *   7. {epoch…} (2026-12-11): epoch seconds of now shifted by h/d/w, `:ms`
 *      for milliseconds, months/years and junk refused (left verbatim), and
 *      a URL holding only {epoch} is still expanded (VJSON reaches it). */

#include "../../lib/datetok.c"

#include <assert.h>

#define NOW ((time_t)1763121600)   /* 2025-11-14T12:00:00Z */

static void expect(const char *tmpl, const char *want) {
  char *got = datetok_expand(tmpl, NOW, 0, 0, 'd');
  if (!got || strcmp(got, want)) {
    fprintf(stderr, "FAIL  \"%s\" -> \"%s\", want \"%s\"\n", tmpl,
            got ? got : "(null)", want);
    exit(1);
  }
  free(got);
}

int main(void) {
  /* 1. unchanged spellings */
  expect("d={date}", "d=2025-11-14");
  expect("d={date-1d}&w={date+2w}", "d=2025-11-13&w=2025-11-28");
  expect("d={date-1m:%Y%m}", "d=202510");
  expect("d={date-1y:%Y}", "d=2024");
  expect("d={date:%Y%m%d:-2}", "d=20251112");
  expect("d={date:%d-%m-%Y:+1}", "d=15-11-2025");
  expect("d={date:%Y-%m-%d:-30}", "d=2025-10-15");
  expect("d={date:@s}&m={date:@ms}", "d=1763121600&m=1763121600000");
  expect("d={date:%Y-%m-%dT%H:%M:%SZ}", "d=2025-11-14T12:00:00Z");
  expect("d={date-365d}&e={date-0000365d}", "d=2024-11-14&e=2024-11-14");

  /* 2. an unsigned ":digits" tail belongs to the format */
  expect("d={date:%Y-%m-%dT00:00:00}", "d=2025-11-14T00:00:00");
  expect("d={date-2d:%Y-%m-%dT23:59}", "d=2025-11-12T23:59");
  expect("d={date:%H:%M:-1}", "d=12:00");          /* signed: still an offset */

  /* 3. an absurd shift is not arithmetic */
  expect("d={date-99999999d}", "d={date-99999999d}");
  expect("d={date+123456789012345678901234567890y}",
         "d={date+123456789012345678901234567890y}");

  /* 4. "{date" at the very end */
  assert(!datetok_present("x{date"));
  assert(datetok_present("x{date}") && datetok_present("x{date-1d}"));
  assert(!datetok_present("x{dated}") && !datetok_present(NULL));
  assert(datetok_expand("x{date", NOW, 0, 0, 'd') == NULL);

  /* 5. an unterminated token is left alone; the next one still renders */
  expect("a={date:%Y&b={q}&c={date}", "a={date:%Y&b={q}&c=2025-11-14");
  expect("a={ago:60&b={q}&c={date}", "a={ago:60&b={q}&c=2025-11-14");

  /* 6. {ago:N} clamps at the epoch */
  expect("s={ago:3600}", "s=2025-11-14T11:00:00Z");
  expect("s={ago:99999999999}", "s=1970-01-01T00:00:00Z");
  expect("s={ago:-5}", "s=2025-11-14T12:00:00Z");

  /* 7. a unit suffix is a unit (it was read as seconds), any other tail is
   *    not a token and is left verbatim so the typo shows */
  expect("s={ago:7d}", "s=2025-11-07T12:00:00Z");
  expect("s={ago:2h}&t={ago:30m}&u={ago:90s}",
         "s=2025-11-14T10:00:00Z&t=2025-11-14T11:30:00Z&u=2025-11-14T11:58:30Z");
  expect("s={ago:1w}", "s=2025-11-07T12:00:00Z");
  expect("s={ago:x}", "s={ago:x}");
  expect("s={ago:7days}", "s={ago:7days}");
  expect("s={ago:}", "s={ago:}");

  /* 8. {quarter} is the quarter of the day {date} renders (2025-11-14: Q4) */
  expect("d={date:%Y}/QTR{quarter}/", "d=2025/QTR4/");
  {
    char *g = datetok_expand("{date:%Y}Q{quarter}", NOW, 0, 0, 'd');   /* no shift */
    assert(g && !strcmp(g, "2025Q4")); free(g);
    g = datetok_expand("{date:%Y}Q{quarter}", NOW, 0, 2, 'm');          /* 2 months back */
    assert(g && !strcmp(g, "2025Q3")); free(g);
    g = datetok_expand("{date:%Y}Q{quarter}", (time_t)1735689599, 0, 0, 'd'); /* 2024-12-31T23:59:59Z */
    assert(g && !strcmp(g, "2024Q4")); free(g);
    g = datetok_expand("{date:%Y}Q{quarter}", (time_t)1735689599, 540, 0, 'd'); /* same instant, JST: 2025-01-01 */
    assert(g && !strcmp(g, "2025Q1")); free(g);
  }
  /* 9. {epoch…} (header item 7) */
  expect("from={epoch-1d}&until={epoch}", "from=1763035200&until=1763121600");
  expect("a={epoch-2h}&b={epoch+1w}&c={epoch-7}", "a=1763114400&b=1763726400&c=1762516800");
  expect("ms={epoch:ms}&s={epoch-1d:s}", "ms=1763121600000&s=1763035200");
  expect("x={epoch-1m}&y={epoch:%Y}&z={epoch-99999999d}",
         "x={epoch-1m}&y={epoch:%Y}&z={epoch-99999999d}");
  expect("old={epoch-999999w}", "old=0");                    /* clamps at 1970 */
  assert(datetok_epoch_present("x{epoch}") && datetok_epoch_present("x{epoch-1d}"));
  assert(!datetok_epoch_present("x{epochs}") && !datetok_epoch_present("x{epoch"));
  assert(datetok_moving_present("a={ago:5}") && !datetok_moving_present("a={q}"));
  assert(datetok_moving_present("QTR{quarter}") && !datetok_moving_present("a={quarters}"));

  printf("test_datetok: OK\n");
  return 0;
}
