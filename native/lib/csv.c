/* lib/csv.c — port of _liveHelpers.js parseCsv + decodeShiftJis. */
#include "csv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <iconv.h>
#include <errno.h>
#include <limits.h>   /* INT_MAX: the repair count's ceiling as an int */
#include <strings.h>

cJSON *csv_parse(const char *text, int headers) {
  return csv_parse_d(text, headers, ',');
}

/* Cells in one line, honouring RFC 4180 quoting. Used only to decide whether a
 * banner line is secretly the header, so it has to agree with the real parser
 * about what a delimiter is — an embedded delimiter inside quotes is not one. */
static int csv_field_count(const char *line, size_t len, char delim) {
  int n = 1, in_q = 0;
  for (size_t i = 0; i < len; i++) {
    char c = line[i];
    if (in_q) {
      if (c == '"') { if (i + 1 < len && line[i + 1] == '"') i++; else in_q = 0; }
    } else if (c == '"') in_q = 1;
    else if (c == delim) n++;
  }
  return n;
}

/* Strip a LEADING comment banner, and recover the header out of it if that is
 * where the publisher put the column names. See csv.h for why this exists.
 * Returns a malloc'd replacement, or NULL to mean "nothing to strip, use the
 * original text". */
static char *csv_strip_banner(const char *text, char delim, const char *prefix,
                              int headers) {
  size_t plen = strlen(prefix);
  const char *p = text;
  const char *last_c = NULL; size_t last_clen = 0;   /* last banner line */
  int skipped = 0;

  for (;;) {
    const char *eol = strchr(p, '\n');
    size_t linelen = eol ? (size_t)(eol - p) : strlen(p);
    size_t body = linelen;
    while (body && (p[body-1] == '\r')) body--;
    const char *t = p;
    size_t tlen = body;
    while (tlen && (*t == ' ' || *t == '\t')) { t++; tlen--; }
    if (tlen == 0) {                       /* blank line inside the banner */
      if (!eol) break;
      skipped = 1; p = eol + 1; continue;
    }
    if (tlen < plen || strncmp(t, prefix, plen) != 0) break;   /* first real line */
    last_c = t; last_clen = tlen;
    skipped = 1;
    if (!eol) { p = t + tlen; break; }
    p = eol + 1;
  }
  if (!skipped) return NULL;               /* no banner — leave the text alone */

  /* Is the last banner line the column-name row? URLhaus writes its header as
   * `# id,dateadded,url,url_status,…`, so dropping the whole banner would take
   * the column names with it and promote the first real record into their
   * place — losing that record AND naming every column after its values. The
   * test is arity: the line, with the prefix peeled off, has to split into
   * exactly as many cells as the first data row, and into more than one. */
  const char *data = p;
  const char *deol = strchr(data, '\n');
  size_t dlen = deol ? (size_t)(deol - data) : strlen(data);
  while (dlen && data[dlen-1] == '\r') dlen--;
  const char *hdr = NULL; size_t hlen = 0;
  if (headers && last_c && dlen) {
    const char *h = last_c + plen;
    size_t hl = last_clen - plen;
    while (hl && (*h == ' ' || *h == '\t')) { h++; hl--; }
    while (hl && (h[hl-1] == ' ' || h[hl-1] == '\t')) hl--;
    int want = csv_field_count(data, dlen, delim);
    if (hl && want > 1 && csv_field_count(h, hl, delim) == want) {
      hdr = h; hlen = hl;
    }
  }

  size_t rest = strlen(data);
  char *out = malloc(hlen + 1 + rest + 1);
  if (!out) return NULL;
  size_t w = 0;
  if (hdr) { memcpy(out, hdr, hlen); w = hlen; out[w++] = '\n'; }
  memcpy(out + w, data, rest);
  out[w + rest] = 0;
  return out;
}

/* The BOM rule csv_parse_impl() states — "it belongs to the FILE, not to its
 * first column name … so every caller and every mode sees the same text" —
 * held for csv_parse_x() only. csv_parse(), csv_parse_d() and csv_parse_dc()
 * (33 call sites, the whole VCSV fleet among them) kept it, so the Federal
 * Reserve's enforcement file stored its first column as "\xEF\xBB\xBF"
 * "Effective Date" and a key naming `Effective Date` resolved on no row.
 * Found 2026-11-24. One helper, called by all three. */
static const char *csv_skip_bom(const char *text) {
  if (text && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
      (unsigned char)text[2] == 0xBF)
    return text + 3;
  return text;
}

cJSON *csv_parse_dc(const char *text, int headers, char delim,
                    const char *comment) {
  text = csv_skip_bom(text);
  if (!text || !comment || !*comment) return csv_parse_d(text, headers, delim);
  char *stripped = csv_strip_banner(text, delim, comment, headers);
  cJSON *r = csv_parse_d(stripped ? stripped : text, headers, delim);
  free(stripped);
  return r;
}

/* Is this line a ruler — nothing but `-`, `=`, `+` and blanks? Fixed-width
 * text tables draw one under their header (JPNIC's as-numbers.txt draws one
 * above it as well), and a ruler split on whitespace is one cell of dashes:
 * a record with no content that would be stored as a finding titled
 * "----------". Only consulted in whitespace mode, where the table is by
 * definition laid out for a human reader; a comma CSV whose first cell is a
 * run of dashes is data and is left alone. */
static int csv_is_ruler(const char *p, size_t len) {
  int seen = 0;
  for (size_t i = 0; i < len; i++) {
    char c = p[i];
    if (c == '-' || c == '=' || c == '+') seen = 1;
    else if (c != ' ' && c != '\t' && c != '\r') return 0;
  }
  return seen;
}

/* The one tokenizer. `delim` is a literal separator of any length; `ws` makes
 * every run of blanks the separator instead (and then `delim` is ignored).
 * Quoting is RFC 4180 in every mode: a delimiter or newline inside "..." is
 * content, which is what keeps a header cell with an embedded line break
 * (MEXT's school-code header has `"設置\n区分"`) as one cell. Returns the
 * positional rows; naming them after a header row is csv_name_rows(). */
static cJSON *csv_rows(const char *text, const char *delim, int ws) {
  const size_t dlen = (delim && *delim) ? strlen(delim) : 1;
  const char dch = (delim && *delim) ? delim[0] : ',';
  const int trim = ws || dch != ',';   /* see the note in csv.h */
  cJSON *rows = cJSON_CreateArray();
  if (!text || !*text) return rows;

  cJSON *cur = cJSON_CreateArray();
  size_t cap = 64, fl = 0;
  char *field = malloc(cap);
  int in_q = 0, have = 0;        /* have: any field/cell started on this row */
  int at_bol = 1;                /* ws mode: no cell has begun on this line  */
  int fresh = 1;                 /* no non-blank content in this field yet   */
  /* An unchecked malloc here wrote through NULL on the very first cell, and
   * the realloc below did the same on any field past 64 bytes while leaking
   * the old buffer. Out of memory has to stop the parse, not corrupt it. */
  if (!field) { cJSON_Delete(cur); return rows; }
  field[0] = 0;

#define PUSH_FIELD() do { field[fl] = 0; \
    const char *v_ = field; \
    if (trim) { while (*v_ == ' ' || *v_ == '\t') v_++; \
                size_t e_ = strlen(v_); \
                while (e_ && (v_[e_-1] == ' ' || v_[e_-1] == '\t')) e_--; \
                field[(v_ - field) + e_] = 0; } \
    cJSON_AddItemToArray(cur, cJSON_CreateString(v_)); fl = 0; have = 1; \
    fresh = 1; \
  } while (0)
#define PUSH_CHAR(c) do { if (fl + 1 >= cap) { size_t nc_ = cap * 2; \
    char *nf_ = realloc(field, nc_); if (!nf_) break; field = nf_; cap = nc_; } \
    field[fl++] = (c); } while (0)

  for (const char *p = text; *p; p++) {
    char ch = *p;
    if (in_q) {
      if (ch == '"') {
        if (p[1] == '"') { PUSH_CHAR('"'); p++; }
        else in_q = 0;
      } else PUSH_CHAR(ch);
      continue;
    }
    if (ws && at_bol) {
      /* Line start: drop leading blanks (column alignment, not a cell), and
       * drop a ruler line whole — it is layout, not a record. */
      const char *eol = strchr(p, '\n');
      size_t linelen = eol ? (size_t)(eol - p) : strlen(p);
      if (csv_is_ruler(p, linelen)) {
        if (!eol) break;
        p = eol;                 /* the loop's p++ steps past the newline */
        continue;
      }
      while (*p == ' ' || *p == '\t') p++;
      ch = *p;
      at_bol = 0;
      if (!ch) break;
    }
    /* RFC 4180, which the header above already claims for every mode: a quote
     * OPENS a quoted field only at the START of that field. A quote anywhere
     * else is an ordinary character. Toggling on every `"` made the parity of
     * the whole file load-bearing, so one mid-field quote re-paired every quote
     * after it and each following record was swallowed into its predecessor.
     *
     * ThreatView's Cobalt Strike C2 feed is the measured case (2026-09-16):
     * 1,180 data lines, 2,353 quotes, five of them opening a host cell like
     * `"qw.execsvct.com,/ms` that never closes on its own line. Toggle-anywhere
     * yields 503 records and the run reports "503 of 503 available"; start-only
     * yields 1,174 (Python's csv module reads the same bytes as 1,177 rows).
     * That was 675 real C2 detections discarded with every gate green.
     *
     * Blanks before the quote do not stop it opening the field, in EVERY mode:
     * `"x", "Tokyo, Japan", "2"` is the commonest hand-written CSV there is,
     * and in comma mode the blank used to count as content, so the quote that
     * followed it was literal and "Tokyo, Japan" was split across two columns
     * (a regression of the start-only rule, which toggle-anywhere had read
     * correctly). The blanks are padding when a quote follows them and are
     * dropped as the quote opens; a blank-led UNQUOTED cell in comma mode
     * keeps its blanks as content, as before (csv.h's note). */
    if (ch == '"' && fresh) { in_q = 1; fresh = 0; fl = 0; }
    else if (ws && (ch == ' ' || ch == '\t')) {
      /* A run of blanks is ONE separator; a run before the newline is none. */
      while (p[1] == ' ' || p[1] == '\t') p++;
      if (p[1] == '\n' || p[1] == '\r' || !p[1]) continue;
      PUSH_FIELD();
    }
    else if (!ws && ch == dch && (dlen == 1 || !strncmp(p, delim, dlen))) {
      PUSH_FIELD();
      p += dlen - 1;
    }
    else if (ch == '\n') {
      PUSH_FIELD();
      cJSON_AddItemToArray(rows, cur);
      cur = cJSON_CreateArray();
      have = 0;
      at_bol = 1;
    } else if (ch == '\r') { /* ignore CR */ }
    else { PUSH_CHAR(ch); if (ch != ' ' && ch != '\t') fresh = 0; }
  }
  /* JS: if (field.length>0 || cur.length>0) { cur.push(field); rows.push } */
  if (fl > 0 || cJSON_GetArraySize(cur) > 0 || have) {
    PUSH_FIELD();
    cJSON_AddItemToArray(rows, cur);
  } else {
    cJSON_Delete(cur);
  }
  free(field);
#undef PUSH_FIELD
#undef PUSH_CHAR
  return rows;
}

/* Row 0 names the columns; every later row becomes an object. Consumes `rows`.
 *
 * Linear in the cells: the rows and cells are walked through their ->next
 * links. cJSON_GetArrayItem(x, i) is O(i), and calling it per cell made a
 * 160 KB header of 80,000 columns cost 17 s (quadratic, per data row too).
 *
 * A header name that repeats keeps its first spelling and the later columns
 * get ".1", ".2" … — the convention hpengine's XML path uses for repeated
 * children. Two JSON keys of one name made the second column unreachable
 * (cJSON_GetObjectItem returns the first), a silent discard of a column. The
 * suffix is found by looking for a name nobody else holds, so it can never
 * collide with a header that genuinely reads "a.1". */
static size_t csv_name_slot(char **names, const int *tab, size_t cap, const char *str) {
  unsigned long x = 5381;
  for (const unsigned char *q = (const unsigned char *)str; *q; q++) x = x * 33 + *q;
  size_t k = x & (cap - 1);
  while (tab[k] >= 0 && strcmp(names[tab[k]], str)) k = (k + 1) & (cap - 1);
  return k;                                     /* the slot holding it, or the empty one */
}

static cJSON *csv_name_rows(cJSON *rows) {
  cJSON *head = rows ? rows->child : NULL;      /* header row, not a record */
  if (!head) { cJSON_Delete(rows); return cJSON_CreateArray(); }
  int nh = cJSON_GetArraySize(head);
  char **names = calloc((size_t)nh + 1, sizeof(char *));
  if (!names) return rows;                      /* keep the positional rows */
  int ni = 0;
  for (cJSON *hc = head->child; hc && ni < nh; hc = hc->next, ni++) {
    const char *h = hc->valuestring ? hc->valuestring : "";
    while (*h == ' ' || *h == '\t') h++;        /* trim() */
    char *t = strdup(h);
    if (!t) break;
    size_t L = strlen(t);
    while (L && (t[L-1]==' '||t[L-1]=='\t'||t[L-1]=='\n'||t[L-1]=='\r')) t[--L]=0;
    names[ni] = t;
  }
  nh = ni;
  /* Disambiguate repeated names through an open-addressing table, so a header
   * of 80,000 columns stays linear. */
  {
    size_t cap = 16;
    while (cap < (size_t)nh * 2 + 2) cap <<= 1;
    int *tab = malloc(cap * sizeof *tab);
    int *cnt = calloc((size_t)nh + 1, sizeof *cnt);   /* repeats seen, per first column */
    if (tab && cnt) {
      for (size_t i = 0; i < cap; i++) tab[i] = -1;
      for (int i = 0; i < nh; i++) {
        size_t k = csv_name_slot(names, tab, cap, names[i]);
        if (tab[k] < 0) { tab[k] = i; continue; }     /* first of its name */
        int first = tab[k];
        size_t base = strlen(names[first]);
        char *nn = malloc(base + 24);
        if (!nn) continue;                            /* keep the repeat as it was */
        size_t k2;
        do {
          snprintf(nn, base + 24, "%s.%d", names[first], ++cnt[first]);
          k2 = csv_name_slot(names, tab, cap, nn);
        } while (tab[k2] >= 0);
        free(names[i]); names[i] = nn;
        tab[k2] = i;
      }
    }
    free(tab); free(cnt);
  }
  cJSON *out = cJSON_CreateArray();
  for (cJSON *row = head->next; row; row = row->next) {
    cJSON *o = cJSON_CreateObject();
    int i = 0;
    for (cJSON *cell = row->child; cell && i < nh; cell = cell->next, i++)
      cJSON_AddStringToObject(o, names[i], cell->valuestring ? cell->valuestring : "");
    for (; i < nh; i++) cJSON_AddStringToObject(o, names[i], "");
    /* Ragged rows: a data row with MORE cells than the header had was cut off
     * at nh and the surplus vanished — a silent discard of real bytes we
     * already paid a request for (docs/SOURCE_EXHAUSTIVENESS.md). There is no
     * name for those columns, so they keep the positional one the headerless
     * mode already uses; nothing is invented and nothing is dropped. */
    cJSON *extra = row->child;
    for (int k = 0; extra && k < nh; k++) extra = extra->next;
    for (int k = nh; extra; extra = extra->next, k++) {
      char key[24];
      snprintf(key, sizeof key, "col%d", k);
      cJSON_AddStringToObject(o, key, extra->valuestring ? extra->valuestring : "");
    }
    cJSON_AddItemToArray(out, o);
  }
  for (int i = 0; i < nh; i++) free(names[i]);
  free(names);
  cJSON_Delete(rows);
  return out;
}

cJSON *csv_parse_d(const char *text, int headers, char delim) {
  text = csv_skip_bom(text);
  char d[2] = { delim, 0 };
  cJSON *rows = csv_rows(text, d, 0);
  return headers ? csv_name_rows(rows) : rows;
}

/* csv_rows' record boundary, without building the record. The quote rule is
 * csv_rows' own, line for line, because a caller that splits a file here and
 * parses each slice with csv_parse_* must split exactly where the parser would
 * have ended the record: a quote opens a field only at the field's start
 * (blanks before it are padding), `""` inside a quoted field is a literal
 * quote, a CR is ignored, and a newline ends the record only outside quotes.
 * A split that disagreed with the parser would cut one record in two and glue
 * the halves onto its neighbours, with every count still adding up. */
size_t csv_record_end(const char *text, size_t len, size_t from, char delim) {
  int in_q = 0, fresh = 1;
  for (size_t i = from; i < len; i++) {
    char ch = text[i];
    if (in_q) {
      if (ch == '"') {
        if (i + 1 < len && text[i + 1] == '"') i++;
        else in_q = 0;
      }
      continue;
    }
    if (ch == '"' && fresh) { in_q = 1; fresh = 0; }
    else if (ch == delim) fresh = 1;
    else if (ch == '\n') return i + 1;
    else if (ch != '\r' && ch != ' ' && ch != '\t') fresh = 0;
  }
  return len;
}

/* ── unterminated-quote recovery ──────────────────────────────────────────
 *
 * RFC 4180 says a quoted field ends at its closing quote, so a line that opens
 * one and never closes it swallows every following line until the next quote
 * appears. That is correct by the letter and catastrophic in practice on a feed
 * that publishes a few malformed rows.
 *
 * (A correction, because the first version of this note got it wrong: it cited
 * ThreatView's C2 feed as the motivating case — 1,178 data lines parsed as 503.
 * That turned out to be a different defect entirely, csv_rows opening a quoted
 * field on ANY `"` so the file's whole quote parity became load-bearing. With
 * that fixed ThreatView needs ZERO repairs and reads 1,173 records. This
 * recovery is still worth having — DataPlane and the GCAT tables do carry
 * genuinely unterminated fields — but it was never what rescued ThreatView.)
 *
 * A quoted field that spans more than `max_lines` physical lines is therefore
 * SUSPECT, and the scan looks ahead to the quote that would close it. If that
 * quote closes the field properly — it is followed by the delimiter, a line
 * end or the end of the text — the field is a genuine multi-line cell and is
 * left exactly as RFC 4180 reads it. Only a field with no closing quote at all,
 * or whose next quote is followed by something else (the opening quote of a
 * later row's field, a stray mid-field quote), is the malformed row it almost
 * certainly is: it is closed at the end of the line that opened it, and parsing
 * continues from the next line. Nothing is invented and nothing is dropped —
 * the opening line keeps the rest of its own text as that field's value, and
 * the lines that were being swallowed become the records they are. The number
 * of repairs is reported through csv_quote_repairs() so the caller can disclose
 * it rather than quietly parse a different file from the one served.
 *
 * The look-ahead is what the line bound alone could not do. A bound of 4
 * cannot tell an unterminated field from a well-formed long one, and long ones
 * are ordinary: a description column with six lines, `1,"l1\n…\nl6",Y`, was
 * split into seven records — five of them junk, the real one truncated — and a
 * `csv-quote-repaired` notice blamed the upstream for a file that was correct.
 * csv_parse_wellformed() (the xlsx path) skips this pass entirely. */
#define CSV_QUOTE_MAX_LINES 4
/* No cap on the number of repairs (review 2026-12-13). There was one of
 * 100,000, and past it the scan simply stopped: every later unterminated
 * field swallowed the lines after it, silently, while csv_quote_repairs()
 * reported 100,000 as if that were all. The fix list grows as needed. */
static _Thread_local int g_csv_repairs = 0;

int csv_quote_repairs(void) { return g_csv_repairs; }

/* Position of the first quote in [from, lim) that is not half of a doubled
 * `""` — the quote that would close a quoted field still open at `from`. `lim`
 * when there is none. `from` and `lim` are never inside a run of quotes (they
 * are line ends or the end of the text), so the pairing is the parser's. */
static size_t csv_scan_close(const char *t, size_t from, size_t lim) {
  for (size_t j = from; j < lim; j++) {
    if (t[j] != '"') continue;
    if (j + 1 < lim && t[j + 1] == '"') { j++; continue; }
    return j;
  }
  return lim;
}

/* Does the quote at `q` close its field properly — followed by the delimiter,
 * a line end, or the end of the text? (In whitespace mode a blank is the
 * delimiter.) `q == n` means there is no closing quote at all. */
static int csv_close_is_proper(const char *t, size_t n, size_t q,
                               const char *delim, size_t dlen, char dch, int ws) {
  if (q >= n) return 0;
  size_t a = q + 1;
  if (a >= n) return 1;
  char c = t[a];
  if (c == '\n' || c == '\r') return 1;
  if (ws) return c == ' ' || c == '\t';
  return c == dch && (dlen == 1 || !strncmp(t + a, delim, dlen));
}

static char *csv_repair_unterminated(const char *text, const char *delim,
                                     int ws, int *repairs) {
  if (!text || !*text) return NULL;
  /* THIS SCAN MUST OPEN A QUOTE EXACTLY WHERE csv_rows OPENS ONE.
   *
   * It used to toggle on any `"`, which was correct while csv_rows did the
   * same — and became wrong the moment csv_rows adopted the RFC rule that a
   * quote opens a field only at that field's START. The two copies then paired
   * the same file's quotes differently, and a pre-pass that disagrees with the
   * parser it is protecting is worse than no pre-pass: it reports a repair
   * count that reads as reassurance.
   *
   * Measured on CVM's fund register (2026-09-16), 97 quotes over 45 lines of
   * 46,806: this scanner saw no over-long span and "repaired" one harmless
   * spot, while csv_rows opened at a field-start quote and swallowed the next
   * 54 lines into a single 59-field record. 46,806 rows parsed as 46,752, the
   * run reported `records=46752 stored=46752` with no collision, and the
   * shortfall was invisible to every count-based check. Two readers of one rule
   * must read it the same way — CLAUDE.md 4c, in the small. */
  const size_t dlen = (delim && *delim) ? strlen(delim) : 1;
  const char  dch  = (delim && *delim) ? delim[0] : ',';
  size_t n = strlen(text), *fix = NULL, nfix = 0, cap = 0, first_nl = 0;
  int in_q = 0, lines = 0, fresh = 1;   /* fresh: at the start of a field */
  int proper = 0;   /* the open field was looked ahead and closes properly */
  /* Look-ahead cache: no closing quote in [c_from, c_at), and c_at is the
   * next one (or n). Repairs rewind the scan, so without it a file with many
   * runaway fields and few quotes would rescan to EOF on every one. */
  size_t c_from = 0, c_at = 0;
  int c_ok = 0;
  for (size_t i = 0; i < n; i++) {
    char c = text[i];
    if (in_q) {
      if (c == '"') {
        if (i + 1 < n && text[i + 1] == '"') i++;
        else { in_q = 0; lines = 0; proper = 0; }
      } else if (c == '\n' && !proper) {
        if (lines == 0) first_nl = i;
        if (++lines > CSV_QUOTE_MAX_LINES) {
          /* Suspect. Where is the quote that would close it? */
          size_t q;
          if (c_ok && i >= c_from && i <= c_at) q = c_at;
          else if (c_ok && i < c_from) {
            size_t j = csv_scan_close(text, i, c_from);
            q = j < c_from ? j : c_at;
            c_from = i; c_at = q;
          } else {
            q = csv_scan_close(text, i, n);
            c_from = i; c_at = q; c_ok = 1;
          }
          if (csv_close_is_proper(text, n, q, delim, dlen, dch, ws)) {
            proper = 1;          /* a genuine long cell: leave it whole */
            continue;
          }
          if (nfix == cap) {
            size_t nc = cap ? cap * 2 : 8;
            size_t *t = realloc(fix, nc * sizeof *t);
            if (!t) { free(fix); return NULL; }
            fix = t; cap = nc;
          }
          /* The closing quote goes before a CR, not between CR and LF: inside
           * the quoted field csv_rows keeps every byte, so a CRLF file's
           * repaired value used to end in a stray "\r". */
          size_t at = first_nl;
          if (at > 0 && text[at - 1] == '\r') at--;
          fix[nfix++] = at;
          /* Re-read from the repaired line's newline: the lines that were being
           * swallowed have their own quoting and must be parsed, not assumed. */
          i = first_nl;
          in_q = 0; lines = 0; fresh = 1;
        }
      }
    }
    /* Field-start bookkeeping, mirroring csv_rows exactly. */
    else if (c == '"' && fresh) { in_q = 1; lines = 0; fresh = 0; }
    else if (c == '\n') fresh = 1;
    else if (ws && (c == ' ' || c == '\t')) fresh = 1;  /* blanks ARE the separator */
    else if (!ws && c == dch && (dlen == 1 || !strncmp(text + i, delim, dlen))) {
      fresh = 1; i += dlen - 1;
    }
    else if (c == '\r') { /* ignored by csv_rows; must not clear field start */ }
    else if (c != ' ' && c != '\t') fresh = 0;   /* blanks keep it, as in csv_rows */
  }
  if (!nfix) { free(fix); return NULL; }
  char *out = malloc(n + nfix + 1);
  if (!out) { free(fix); return NULL; }
  size_t w = 0, src = 0;
  for (size_t k = 0; k < nfix; k++) {
    size_t len = fix[k] - src;
    memcpy(out + w, text + src, len);
    w += len;
    out[w++] = '"';                    /* close the field at its own line end */
    src = fix[k];
  }
  memcpy(out + w, text + src, n - src);
  w += n - src;
  out[w] = 0;
  free(fix);
  *repairs = nfix > (size_t)INT_MAX ? INT_MAX : (int)nfix;
  return out;
}

static cJSON *csv_parse_impl(const char *text, int headers, const char *delim,
                             int skip_lines, const char *comment, int repair) {
  if (!text) text = "";
  /* A UTF-8 BOM belongs to the FILE, not to its first column name. Kawasaki's
   * licence registers open with EF BB BF, so the header parsed as
   * "\xEF\xBB\xBF施設名称" and every record keyed that column under a name no
   * row can declare: `title_keys = "施設名称"` finds nothing, and the miss is
   * invisible because the column is plainly there in the stored properties.
   * Measured 2026-09-19 across nine Kawasaki rows. Stripped here — before
   * skip_lines, the banner strip and the quote repair — so every caller and
   * every mode sees the same text. */
  if ((unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
      (unsigned char)text[2] == 0xBF)
    text += 3;
  /* Physical lines, before anything else looks at the text: the title line
   * sits ABOVE the header, so it has to go before header detection. A title
   * is prose, not a row, so no quoting rule is applied to it — the quoted
   * line breaks that matter are the header's and the records', and those are
   * parsed below exactly as before. Running out of lines leaves an empty text,
   * which parses to no rows — an honest empty, not a fabricated one. */
  for (int i = 0; i < skip_lines && *text; i++) {
    const char *eol = strchr(text, '\n');
    text = eol ? eol + 1 : text + strlen(text);
  }
  int ws = delim && !strcmp(delim, "ws");
  const char *lit = ws ? NULL : delim;
  char *stripped = NULL;
  if (comment && *comment) {
    /* csv_strip_banner's arity test wants one delimiter character. In
     * whitespace mode a blank is the honest answer; a multi-character literal
     * is tested on its first byte, which only ever affects whether a banner
     * line is promoted to the header — never what the data rows contain. */
    char dc = ws ? ' ' : (lit && *lit ? lit[0] : ',');
    stripped = csv_strip_banner(text, dc, comment, headers);
  }
  g_csv_repairs = 0;
  char *repaired = repair
    ? csv_repair_unterminated(stripped ? stripped : text, lit, ws, &g_csv_repairs)
    : NULL;
  cJSON *rows = csv_rows(repaired ? repaired : (stripped ? stripped : text),
                         lit, ws);
  free(repaired);
  free(stripped);
  return headers ? csv_name_rows(rows) : rows;
}

cJSON *csv_parse_x(const char *text, int headers, const char *delim,
                   int skip_lines, const char *comment) {
  return csv_parse_impl(text, headers, delim, skip_lines, comment, 1);
}

/* Text whose quoting is well-formed BY CONSTRUCTION skips the repair pre-pass.
 *
 * The repair exists for upstream files that open a quote and never close it.
 * Its test — a quoted field spanning more than CSV_QUOTE_MAX_LINES physical
 * lines — cannot tell that apart from a genuine long cell, and the CSV that
 * lib/xlsx.c writes is full of genuine long cells: Excel users put line breaks
 * inside cells freely, and csv_put_cell quotes every one of them per RFC 4180.
 * Run through the repair, each such cell was closed at its first line and the
 * rest of its lines were parsed as records of their own.
 *
 * Measured 2026-10-02 on the FSA register of pro-investor fund notifiers
 * (menkyoj/tokurei/011.xlsx): 4,590 data rows, 1,690 cells of 5 to 44 lines (a
 * fund's articles of incorporation, one purpose per line). The run read
 * "emitted 19052 of 19052 available [36846 empty]" and stored 12,323 — every
 * count larger than the truth and the collision guard the only thing that
 * noticed. Through this entry point the same text parses to 4,590 rows.
 * csv_quote_repairs() reads 0 afterwards: nothing was repaired. */
cJSON *csv_parse_wellformed(const char *text, int headers, const char *delim,
                            int skip_lines, const char *comment) {
  return csv_parse_impl(text, headers, delim, skip_lines, comment, 0);
}

int csv_is_utf8(const char *s, size_t n) {
  const unsigned char *p = (const unsigned char *)s;
  for (size_t i = 0; i < n; ) {
    unsigned char c = p[i];
    size_t need;
    if (c < 0x80) { i++; continue; }
    else if (c < 0xC2) return 0;          /* stray continuation, or C0/C1: overlong */
    else if ((c & 0xE0) == 0xC0) need = 1;
    else if ((c & 0xF0) == 0xE0) need = 2;
    else if (c <= 0xF4) need = 3;         /* F5..FF would pass U+10FFFF */
    else return 0;
    if (i + need >= n) return 0;          /* truncated sequence */
    for (size_t k = 1; k <= need; k++)
      if ((p[i + k] & 0xC0) != 0x80) return 0;
    /* The second byte narrows three lead bytes: E0 80..9F is an overlong,
     * ED A0..BF is a UTF-16 surrogate, F0 80..8F is an overlong and F4 90..
     * is past U+10FFFF. Such "text" is not UTF-8, so it must not pass for it. */
    if (c == 0xE0 && p[i + 1] < 0xA0) return 0;
    if (c == 0xED && p[i + 1] > 0x9F) return 0;
    if (c == 0xF0 && p[i + 1] < 0x90) return 0;
    if (c == 0xF4 && p[i + 1] > 0x8F) return 0;
    i += need + 1;
  }
  return 1;
}

/* Generalised out of csv_decode_sjis, which had the encoding baked into one
 * string. hpengine can now be told a row's charset explicitly — the 2ch-family
 * boards are Japanese sites on .to and .net, so the `.jp` host heuristic
 * rightly refuses them — and EUC-JP is still served by older Japanese sites,
 * so the source encoding is a parameter. */
char *csv_decode_charset(const char *buf, size_t len, const char *from) {
  if (!buf) return NULL;
  /* Every spelling of "Shift_JIS", and no encoding named at all, is read as
   * CP932 — the same answer csv_decode_sjis() gives, so the two entry points
   * cannot disagree. glibc's SHIFT_JIS is strict JIS X 0208 and REJECTS the
   * NEC/IBM extensions Japanese content is full of (㈱ ① 髙 﨑), after which
   * this function fails closed and the whole document comes back undecoded;
   * CP932 is a strict superset, so it can only turn a failure into a success.
   * An iconv that does not know the name CP932 (glibc and GNU libiconv both
   * do) falls back to the strict SHIFT_JIS this file always used, rather than
   * failing closed on every Japanese body. No cached probe: a static flag
   * written from the scheduler's workers is a data race TSan would rightly
   * flag, and iconv_open is already paid per call. */
  if (!from || !from[0] || !strcasecmp(from, "SHIFT_JIS") || !strcasecmp(from, "SHIFT-JIS") ||
      !strcasecmp(from, "SJIS") || !strcasecmp(from, "MS_KANJI") || !strcasecmp(from, "CSSHIFTJIS"))
    from = "CP932";
  iconv_t cd = iconv_open("UTF-8", from);
  if (cd == (iconv_t)-1 && !strcmp(from, "CP932"))
    cd = iconv_open("UTF-8", "SHIFT_JIS");
  if (cd == (iconv_t)-1) {
    char *c = malloc(len + 1);
    if (!c) return NULL;
    memcpy(c, buf, len); c[len] = 0; return c;
  }
  size_t in_left = len, out_cap = len * 3 + 1, out_left = out_cap;
  char *out = malloc(out_cap);
  if (!out) { iconv_close(cd); return NULL; }
  char *in_p = (char *)buf, *out_p = out;
  int failed = 0, truncated_tail = 0;
  while (in_left > 0) {
    size_t r = iconv(cd, &in_p, &in_left, &out_p, &out_left);
    if (r == (size_t)-1) {
      if (errno == E2BIG) {
        size_t used = (size_t)(out_p - out);
        char *no = realloc(out, out_cap * 2);
        if (!no) { failed = 1; break; }
        out = no; out_cap *= 2;
        out_p = out + used; out_left = out_cap - used;
        continue;
      }
      /* EINVAL is ONE incomplete multibyte sequence at the very end of the
       * input (a body cut at a byte boundary). Everything before it decoded
       * fine; throwing the whole document away for one trailing byte was the
       * old behaviour. Keep the prefix and mark where the cut was with U+FFFD
       * rather than dropping the byte unannounced. */
      if (errno == EINVAL) { truncated_tail = 1; break; }
      failed = 1; break;          /* invalid → JS catch → utf8 */
    }
  }
  iconv_close(cd);
  if (failed) {
    free(out);
    char *c = malloc(len + 1);
    if (!c) return NULL;
    memcpy(c, buf, len); c[len] = 0; return c;
  }
  if (truncated_tail) {
    if (out_left < 4) {                        /* room for U+FFFD + NUL */
      size_t used = (size_t)(out_p - out);
      char *no = realloc(out, used + 4);
      if (!no) { free(out); return NULL; }
      out = no; out_p = out + used;
    }
    memcpy(out_p, "\xEF\xBF\xBD", 3); out_p += 3;
  }
  *out_p = 0;
  return out;
}

/* CP932, not strict SHIFT_JIS (fixed 2026-11-07). glibc's "SHIFT_JIS" is JIS
 * X 0208 only and REJECTS the NEC/IBM extension rows Japanese web content uses
 * — ① ② … (0x8740..), the NEC-selected IBM kanji, the IBM extensions — and
 * csv_decode_charset() fails closed, so ONE such pair anywhere made the whole
 * body come back verbatim and be stored as mojibake. lib/hpengine.c learned
 * this on the Machi BBS boards (machi.to transcoded to mojibake where open2ch
 * did not, from the same code path) and switched to CP932 — but this function
 * is the OTHER copy of the same decision: feedlib's feed_get_text /
 * feed_get_text / feed_get_json_h / feed_post_json, lib/rss_atom.c and
 * jocore.h's jo_get() all reach it, and it kept the strict name. Found by an
 * audit that read every Shift_JIS decode in the tree; measured with iconv(1)
 * on 2026-11-07: `printf '\x87\x40' | iconv -f SHIFT_JIS` fails ("illegal
 * input sequence at position 0") where `-f CP932` answers ①. CP932 is a
 * superset of Shift_JIS in what it ACCEPTS, so this can only turn a
 * fail-closed copy into a decode; the fallback behaviour (verbatim copy on an
 * undecodable body, and strict SHIFT_JIS where an iconv has no CP932) is
 * unchanged.
 *
 * It is NOT byte-identical in what it PRODUCES for a few code points, and that
 * difference is a second fix rather than a cost — measured the same day with
 * iconv(1): strict SHIFT_JIS reads 0x5C as U+00A5 (¥) and 0x7E as U+203E (‾),
 * so a decoded JSON body had every backslash escape turned into "¥" and every
 * "~" in a URL into an overline; CP932 keeps both ASCII. Four JIS symbols also
 * map to their fullwidth CP932 forms (0x8160 〜→～, 0x817C −→－, 0x8191 ¢→￠,
 * 0x8192 £→￡), which is what Windows-authored Japanese text means by them and
 * what hpengine's rows already store. A record whose uid is a content hash and
 * whose text carries one of those four will re-key once. */
char *csv_decode_sjis(const char *buf, size_t len) {
  return csv_decode_charset(buf, len, "CP932");
}
