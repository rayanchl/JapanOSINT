/* collectors/sources/_sec_submissions.inc — the URL of an older EDGAR
 * submissions file.
 *
 * A company's `filings.recent` block holds only its latest ~1,000 filings;
 * the rest sit in files named under `filings.files[]` and served from the
 * same submissions directory. Two collectors read them (sec_edgar.c for the
 * whole filing list, sec_filing_diff.c for the two latest 10-Ks): ONE spelling
 * of the endpoint, here. */
#ifndef JO_SEC_SUBMISSIONS_INC
#define JO_SEC_SUBMISSIONS_INC

#include <stdio.h>

/* 1 and `out` set to the file's URL; 0 when it does not fit (never fetched
 * truncated: a cut name would ask for another file). */
static inline int sec_submissions_file_url(char *out, size_t cap, const char *name) {
  int n = snprintf(out, cap, "https://data.sec.gov/submissions/%s", name);
  return n > 0 && (size_t)n < cap;
}

#endif
