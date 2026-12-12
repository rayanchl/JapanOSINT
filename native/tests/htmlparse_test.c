/* tests/htmlparse_test.c — offline unit test for lib/htmlparse.c's html_attr().
 *
 *   make htmlparsetest && ./bin/htmlparse_test
 *
 * html_attr() used to look for the attribute NAME as a bare substring with no
 * left boundary, so on lazy-loading camera markup
 *
 *     <img data-src="spinner.gif" src="snapshot.jpg">
 *
 * a lookup for "src" returned "spinner.gif" — the scrapers stored the
 * placeholder and never saw the real snapshot URL. Nothing about that is
 * visible at compile time and it needs no network to check, so it is pinned
 * here. The rest of the cases are the shapes the 13 in-tree call sites rely
 * on (href/title/src on an <a>/<img> header buffer, capitalised XML attributes
 * on a tag buffer that starts at '<', and a tag buffer that starts directly at
 * the attribute name). */
#include "../lib/htmlparse.h"
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
static void ok(int cond, const char *what) {
  printf("%s  %s\n", cond ? "  ok  " : "FAIL  ", what);
  if (!cond) g_fail++;
}

/* assert html_attr(s, attr) == want ("" means "must not match") */
static void want(const char *s, const char *attr, const char *expect,
                 const char *what) {
  char buf[256];
  int rc = html_attr(s, attr, buf, sizeof buf);
  int good = *expect ? (rc == 1 && strcmp(buf, expect) == 0)
                     : (rc == 0 && buf[0] == 0);
  if (!good)
    printf("      got rc=%d value=\"%s\", expected \"%s\"\n", rc, buf, expect);
  ok(good, what);
}

int main(void) {
  /* 1. THE BUG: a prefixed attribute must not answer for the bare name. */
  want("<img data-src=\"LAZY.jpg\" src=\"REAL.jpg\">", "src", "REAL.jpg",
       "data-src does not satisfy src (lazy-load markup)");
  want("<img data-src=\"LAZY.jpg\">", "src", "",
       "data-src alone is not a src at all");
  want("<div data-id=\"7\" id=\"real\">", "id", "real",
       "data-id does not satisfy id");
  want("<img ng-src=\"LAZY.jpg\" src=\"REAL.jpg\">", "src", "REAL.jpg",
       "ng-src does not satisfy src");

  /* 2. the genuine attribute still resolves, wherever it sits in the tag. */
  want("<img src=\"REAL.jpg\" alt=\"x\">", "src", "REAL.jpg",
       "a genuine src resolves (first attribute)");
  want("<a class=\"c\" href=\"/en/view/12/\">", "href", "/en/view/12/",
       "a genuine href resolves (later attribute)");
  want("<a\n  href=\"/x\">", "href", "/x",
       "newline before the attribute is a boundary");
  want("<a\thref=\"/x\">", "href", "/x",
       "tab before the attribute is a boundary");

  /* 3. buffer that begins AT the attribute name (tdnet_disclosure.c builds
   *    such tag buffers) — start of buffer is a boundary. */
  want("src=\"REAL.jpg\">", "src", "REAL.jpg",
       "attribute at the very start of the buffer resolves");
  want("<src=\"REAL.jpg\">", "src", "REAL.jpg",
       "attribute right after '<' resolves");

  /* 4. all three quoting styles. */
  want("<img src=\"double.jpg\">", "src", "double.jpg",
       "double-quoted value");
  want("<img src='single.jpg'>", "src", "single.jpg",
       "single-quoted value");
  want("<img src=unquoted.jpg>", "src", "unquoted.jpg",
       "unquoted value (terminated by '>')");
  want("<img src=unquoted.jpg alt=\"x\">", "src", "unquoted.jpg",
       "unquoted value (terminated by whitespace)");
  want("<img src = \"spaced.jpg\">", "src", "spaced.jpg",
       "spaces around '=' tolerated");

  /* 5. the name appearing INSIDE a value must not confuse the scan. */
  want("<a href=\"/img/src/photo.jpg\" title=\"t\">", "href",
       "/img/src/photo.jpg", "value containing the attr name is unaffected");
  want("<a href=\"/img/src/photo.jpg\">", "src", "",
       "attr name inside another attribute's VALUE is not a match");
  want("<a title=\"see href=/x\" href=\"/real\">", "href", "/real",
       "a fake 'href=' inside a quoted value loses to the real one");

  /* 6. a longer name must not be answered by its own prefix, and vice versa
   *    (the right boundary — `srcset` is a different attribute from `src`). */
  want("<img srcset=\"a.jpg 1x\" src=\"REAL.jpg\">", "src", "REAL.jpg",
       "srcset does not satisfy src");
  want("<img srcset=\"a.jpg 1x\">", "src", "",
       "srcset alone is not a src");

  /* 7. case-insensitive names, as the header promises and
   *    cert_mitre_cwe_capec.c relies on (`ID=`, `Name=`, `Status=`). */
  want("<Attack_Pattern ID=\"66\" Name=\"SQL Injection\" Status=\"Stable\">",
       "Name", "SQL Injection", "capitalised XML attribute resolves");
  want("<Attack_Pattern ID=\"66\" Abstraction=\"Standard\">", "ID", "66",
       "short capitalised attribute resolves");
  want("<IMG SRC=\"REAL.jpg\">", "src", "REAL.jpg",
       "attribute name match is case-insensitive");

  /* 8. degenerate inputs return an honest 0 rather than reading past the end. */
  want("<img src=\"unterminated.jpg>", "src", "", "unterminated quote → no match");
  want("", "src", "", "empty buffer → no match");
  want("<img>", "src", "", "no such attribute → no match");
  {
    char buf[8];
    int rc = html_attr(NULL, "src", buf, sizeof buf);
    ok(rc == 0 && buf[0] == 0, "NULL haystack → no match, out cleared");
    rc = html_attr("<img src=\"0123456789abcdef\">", "src", buf, sizeof buf);
    ok(rc == 1 && strcmp(buf, "0123456") == 0,
       "oversized value truncates to the caller's buffer");
  }

  /* Regression: a name=value fragment inside ANOTHER attribute's quoted text
   * used to beat the tag's real attribute, because the bad-character filter
   * only fires when the closing quote is glued to the value. MITRE's CWE/CAPEC
   * XML — which cert_mitre_cwe_capec.c passes whole blocks of — has exactly
   * this shape. Quoted values now win outright over unquoted ones. */
  printf("a quoted value beats a name=value fragment inside another value\n");
  {
    char v[64];
    ok(html_attr("<Weakness Description=\"compare Name=Other here\" "
                 "Name=\"Real Name\">", "Name", v, sizeof v) &&
       strcmp(v, "Real Name") == 0,
       "the tag's real quoted Name wins over the one inside Description");
    ok(html_attr("Contact us: href=mailto:a@b.c <a href=\"/real\">",
                 "href", v, sizeof v) && strcmp(v, "/real") == 0,
       "a quoted href wins over a bare one sitting in preceding prose");
    ok(html_attr("<img src=snapshot.jpg>", "src", v, sizeof v) &&
       strcmp(v, "snapshot.jpg") == 0,
       "a genuinely unquoted value still resolves when no quoted one exists");
    ok(html_attr("<img data-src=\"spinner.gif\" src=\"snapshot.jpg\">",
                 "src", v, sizeof v) && strcmp(v, "snapshot.jpg") == 0,
       "and the original data-src boundary fix still holds");
  }

  printf("html_table_parse: a rectangular grid, whatever the markup\n");
  {
    const char *doc =
      "<p>intro</p><table id=nav><tr><td>menu</td></tr></table>"
      "<TABLE class=\"reg\"><caption>登録業者一覧</caption>"
      "<thead><tr><th>番号</th><th colspan=2>名称</th><th>所在地</th></tr></thead>"
      "<tbody>"
      "<tr><td rowspan=2>関東</td><td><a href=\"/d/1\">A&amp;B 株式会社</a></td><td>A&nbsp;B</td><td>東京都<br>千代田区</td></tr>"
      "<tr><td>C&#x6CB3;社</td><td>&#67;</td><td>横浜市</td></tr>"
      "<tr><td>近畿</td><td colspan=3>大阪 <table><tr><td>nested</td></tr></table> 支店</td></tr>"
      "<tr><td></td><td> </td><td></td><td></td></tr>"
      "</tbody></TABLE>";
    html_table tb;
    int found = html_table_parse(doc, "登録業者", 0, &tb);
    ok(found && tb.nrows == 5 && tb.width == 4, "the matching table, 5 rows x 4 columns (the nav table skipped)");
    if (found && tb.nrows == 5) {
      ok(!strcmp(tb.rows[0].cells[1].text, "名称") && !strcmp(tb.rows[0].cells[2].text, ""),
         "colspan: the extra slot is empty, so columns stay aligned");
      ok(!strcmp(tb.rows[1].cells[1].text, "A&B 株式会社") && tb.rows[1].cells[1].href &&
         !strcmp(tb.rows[1].cells[1].href, "/d/1"), "entities decoded, the cell's link kept raw");
      ok(!strcmp(tb.rows[1].cells[2].text, "A B") && !strcmp(tb.rows[1].cells[3].text, "東京都 千代田区"),
         "&nbsp; and <br> are spaces");
      ok(!strcmp(tb.rows[2].cells[0].text, "関東"), "rowspan carries the cell down");
      ok(!strcmp(tb.rows[2].cells[1].text, "C\xe6\xb2\xb3\xe7\xa4\xbe") && !strcmp(tb.rows[2].cells[2].text, "C"),
         "numeric entities, hex and decimal, become UTF-8");
      ok(!strcmp(tb.rows[3].cells[1].text, "大阪 nested 支店") && !strcmp(tb.rows[3].cells[3].text, ""),
         "a nested table is text in its cell, never rows of its own");
      ok(tb.rows[4].ncells == 4 && !strcmp(tb.rows[4].cells[1].text, ""), "an empty row is still the table's width");
    }
    html_table_free(&tb);
    ok(html_table_parse(doc, NULL, 1, &tb) && tb.nrows == 5, "no `must`: table_index counts every table");
    html_table_free(&tb);
    ok(!html_table_parse(doc, "no such text", 0, &tb), "no matching table -> 0, not an empty success");
    ok(html_table_parse("<table><td>a<td>b<tr><td>c<td>d</table>", NULL, 0, &tb) &&
       tb.nrows == 2 && !strcmp(tb.rows[0].cells[1].text, "b") && !strcmp(tb.rows[1].cells[0].text, "c"),
       "omitted </td> and </tr>, and a cell before any <tr>");
    ok(!tb.capped_rows && !tb.capped_width, "an ordinary table is not capped");
    html_table_free(&tb);

    /* The memory bounds on untrusted HTML say when they cut a table: a short
     * table is otherwise indistinguishable from a complete one (rule 2). */
    { size_t cells = 65536 + 1000 + 64, n = 0;   /* past the bound AND its slack */
      char *wide = malloc(cells * 7 + 64);
      if (wide) {
        n += (size_t)sprintf(wide + n, "<table><tr>");
        for (size_t k = 0; k < cells; k++) { memcpy(wide + n, "<td>x", 5); n += 5; }
        n += (size_t)sprintf(wide + n, "</table>");
        ok(html_table_parse(wide, NULL, 0, &tb) && tb.capped_width && !tb.capped_rows &&
           tb.width == 65536 + 1000, "a row wider than HT_MAX_WIDTH + slack is cut there AND flagged");
        html_table_free(&tb);
        /* Inside the slack nothing is lost, so nothing is flagged. */
        wide[0] = 0; n = 0;
        n += (size_t)sprintf(wide + n, "<table><tr>");
        for (size_t k = 0; k < 65536 + 8; k++) { memcpy(wide + n, "<td>x", 5); n += 5; }
        n += (size_t)sprintf(wide + n, "</table>");
        ok(html_table_parse(wide, NULL, 0, &tb) && !tb.capped_width && tb.width == 65536 + 8,
           "a wide row that still fits loses nothing and is not flagged");
        html_table_free(&tb);
        free(wide);
      } }
    { size_t rows = 1000000 + 4, n = 0;
      char *tall = malloc(rows * 9 + 64);
      if (tall) {
        n += (size_t)sprintf(tall + n, "<table>");
        for (size_t k = 0; k < rows; k++) { memcpy(tall + n, "<tr><td>y", 9); n += 9; }
        n += (size_t)sprintf(tall + n, "</table>");
        /* The 1,000,000-row bound was lifted on 2026-12-06 ("keep all data");
         * HT_MAX_ROWS is now only the int overflow guard. */
        ok(html_table_parse(tall, NULL, 0, &tb) && !tb.capped_rows && tb.nrows == (int)rows,
           "a table of a million and four rows is read whole, not cut at 1,000,000");
        html_table_free(&tb);
        free(tall);
      } }
  }

  /* The strongest label for a link wins, not the first anchor's (audit
   * 2026-10-02 open item 6, the Gifu Shimbun list): an icon anchor whose label
   * was borrowed from a neighbour, then the headline anchor to the same link. */
  printf("html_label_offer: the strongest label per link, in first-seen order\n");
  {
    html_label_set ls = {0};
    ok(html_label_offer(&ls, "/a/409812", "9月26日 10:00", HTML_LABEL_CONTEXT) == 1,
       "an icon anchor's borrowed caption opens the link's entry");
    ok(html_label_offer(&ls, "/a/774427", "photo of the campus", HTML_LABEL_IMG) == 1,
       "a second link is a second entry");
    ok(html_label_offer(&ls, "/a/409812", "岐阜新聞・中学3年模試", HTML_LABEL_TEXT) == 0,
       "the headline anchor to the same link is not a new entry");
    ok(ls.n == 2 && !strcmp(ls.v[0].label, "岐阜新聞・中学3年模試") &&
       ls.v[0].strength == HTML_LABEL_TEXT,
       "…but its link text replaces the borrowed caption");
    ok(html_label_offer(&ls, "/a/774427", "大学の理系人材ニーズ高まる", HTML_LABEL_TEXT) == 0 &&
       !strcmp(ls.v[1].label, "大学の理系人材ニーズ高まる"),
       "link text also beats an image's alt text");
    ok(html_label_offer(&ls, "/a/409812", "詳しく読む", HTML_LABEL_TEXT) == 0 &&
       !strcmp(ls.v[0].label, "岐阜新聞・中学3年模試"),
       "between equal strengths the FIRST label stays (all-text links keep their titles)");
    ok(html_label_offer(&ls, "/a/409812", "an image", HTML_LABEL_IMG) == 0 &&
       !strcmp(ls.v[0].label, "岐阜新聞・中学3年模試"),
       "a weaker label never replaces a stronger one");
    ok(html_label_offer(&ls, "/a/1", "text first", HTML_LABEL_TEXT) == 1 &&
       html_label_offer(&ls, "/a/1", "alt later", HTML_LABEL_IMG) == 0 &&
       !strcmp(ls.v[2].label, "text first"),
       "text then image: the text stays");
    ok(ls.n == 3 && !strcmp(ls.v[0].key, "/a/409812") && !strcmp(ls.v[1].key, "/a/774427") &&
       !strcmp(ls.v[2].key, "/a/1"),
       "every link offered is kept once, in the order it first appeared");
    ok(ls.v[0].nothers == 2 && !strcmp(ls.v[0].others[0], "詳しく読む") &&
       !strcmp(ls.v[0].others[1], "an image"),
       "every label the page gave the link that did not win is kept as an other label");
    ok(html_label_offer(&ls, "/a/409812", "an image", HTML_LABEL_IMG) == 0 &&
       html_label_offer(&ls, "/a/409812", "10月1日", HTML_LABEL_CONTEXT) == 0 &&
       ls.v[0].nothers == 2,
       "…once each, and never a borrowed label (the replaced date was another card's)");

    /* The containment rule: a stronger label does not replace one that
     * already says everything it says (replay of 1,127 HTML rows: a camera's
     * alt with its full location over the link text naming the spot; a full
     * headline in an alt over the same headline cut short in the text). */
    ok(html_label_offer(&ls, "/cam/1", "嬉野市嬉野町　不動山　上　国道34号(75k880)",
                        HTML_LABEL_IMG) == 1 &&
       html_label_offer(&ls, "/cam/1", "不動山　上", HTML_LABEL_TEXT) == 0 &&
       !strcmp(ls.v[3].label, "嬉野市嬉野町　不動山　上　国道34号(75k880)") &&
       ls.v[3].nothers == 1 && !strcmp(ls.v[3].others[0], "不動山　上"),
       "link text contained in the alt does not displace it (and is kept)");
    ok(html_label_offer(&ls, "/n/1", "最後の「えちご・くびき野100キロマラソン」、悪天候の初回や新型コロナウイルス禍越え30年",
                        HTML_LABEL_IMG) == 1 &&
       html_label_offer(&ls, "/n/1", "最後の「えちご・くびき野100キロマラソン」、悪天候の初回や新型コロナウイル...",
                        HTML_LABEL_TEXT) == 0 &&
       !strcmp(ls.v[4].label, "最後の「えちご・くびき野100キロマラソン」、悪天候の初回や新型コロナウイルス禍越え30年"),
       "a headline cut short with an ellipsis does not displace the whole one");
    ok(html_label_offer(&ls, "/home", "愛知労働局", HTML_LABEL_IMG) == 1 &&
       html_label_offer(&ls, "/home", "ホーム", HTML_LABEL_TEXT) == 0 &&
       !strcmp(ls.v[5].label, "ホーム") && !strcmp(ls.v[5].others[0], "愛知労働局"),
       "link text that says something else still wins, and the alt is kept beside it");
    ok(html_label_covers("Report 2026 (PDF)", "Report  2026") &&
       html_label_covers("a\xE3\x80\x80" "b", "ab") && html_label_covers("abc", "ab\xE2\x80\xA6") &&
       !html_label_covers("ab", "abc") && !html_label_covers(NULL, "a") &&
       html_label_covers("x", ""),
       "html_label_covers ignores whitespace (incl. U+3000) and a trailing ellipsis");
    ok(html_label_offer(&ls, NULL, "x", HTML_LABEL_TEXT) == -1 &&
       html_label_offer(NULL, "/k", "x", HTML_LABEL_TEXT) == -1,
       "degenerate arguments are refused, not dereferenced");
    html_label_free(&ls);
    ok(ls.n == 0 && ls.v == NULL, "html_label_free leaves an empty, reusable set");
  }

  /* Both sets are hashed: PYPI_SIMPLE_INDEX is one listing of 824,355 links,
   * and a linear lookup per anchor made that page quadratic. The index is
   * rebuilt as the set grows, so check lookups across many rebuilds. */
  printf("the link sets stay exact across index rebuilds\n");
  {
    html_label_set ls = {0};
    html_seen sn = {0};
    char k[32];
    int fresh = 1, again = 1, seen_ok = 1;
    for (int i = 0; i < 20000; i++) {
      snprintf(k, sizeof k, "/simple/p%d/", i);
      if (html_label_offer(&ls, k, "img", HTML_LABEL_IMG) != 1) fresh = 0;
      if (!html_seen_add(&sn, k)) seen_ok = 0;
    }
    for (int i = 0; i < 20000; i += 7) {
      snprintf(k, sizeof k, "/simple/p%d/", i);
      if (html_label_offer(&ls, k, "text", HTML_LABEL_TEXT) != 0) again = 0;
      if (html_seen_add(&sn, k) || !html_seen_has(&sn, k)) seen_ok = 0;
    }
    ok(fresh && ls.n == 20000, "20,000 distinct links are 20,000 entries");
    ok(again && !strcmp(ls.v[7].label, "text") && !strcmp(ls.v[8].label, "img") &&
       !strcmp(ls.v[19999 - 19999 % 7].label, "text"),
       "a re-offered link is found after every rebuild, and only it is upgraded");
    ok(seen_ok && sn.n == 20000 && !html_seen_has(&sn, "/simple/absent/") &&
       !strcmp(sn.v[12345], "/simple/p12345/"),
       "the seen-set dedupes exactly, keeps insertion order, and finds no phantom");
    html_label_free(&ls);
    html_seen_free(&sn);
  }


  /* LIB-02. Repeated / unclosed <table> with a `must` that misses is linear:
   * it was O(n^2) (140 KB 3.4 s, 560 KB 60 s). */
  {
    size_t n = 100000;                       /* 700 KB of "<table>" */
    char *b = malloc(n * 7 + 1);
    for (size_t i = 0; i < n; i++) memcpy(b + i * 7, "<table>", 7);
    b[n * 7] = 0;
    clock_t t0 = clock();
    html_table t;
    int r = html_table_parse(b, "zzz", 0, &t);
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    ok(r == 0 && secs < 2.0, "LIB-02: 100,000 unclosed <table> with a missing must is linear");
    html_table_free(&t);
    free(b);
    /* same answers as before on nested/must selection */
    const char *h = "<table><tr><td>a</td></tr></table>"
                    "<table><tr><td>needle</td></tr><tr><td><table><tr><td>inner</td></tr></table></td></tr></table>";
    r = html_table_parse(h, "needle", 0, &t);
    ok(r == 1 && t.nrows == 2 && !strcmp(t.rows[0].cells[0].text, "needle"),
       "LIB-02: the first table containing `must` is selected, its nested table folded in");
    html_table_free(&t);
    r = html_table_parse(h, "inner", 2, &t);
    ok(r == 0, "LIB-02: table_index counts only tables that contain `must` (outer + nested = 2)");
    html_table_free(&t);
    r = html_table_parse(h, "inner", 0, &t);
    ok(r == 1 && t.nrows == 2, "LIB-02: an outer table whose nested table holds `must` matches");
    html_table_free(&t);
  }
  /* LIB-14. Numeric entities: out of range -> U+FFFD, malformed -> verbatim. */
  {
    html_table t;
    int r = html_table_parse("<table><tr><td>a&#1114112;b&#-5;c&#xD800;d&#65;</td></tr></table>", NULL, 0, &t);
    ok(r == 1 && t.nrows == 1 &&
       !strcmp(t.rows[0].cells[0].text, "a\xEF\xBF\xBD" "b&#-5;c\xEF\xBF\xBD" "dA"),
       "LIB-14: >U+10FFFF and a surrogate become U+FFFD, '&#-5;' stays text, '&#65;' is 'A'");
    html_table_free(&t);
  }
  printf(g_fail ? "\n%d FAILURES\n" : "\nall passed\n", g_fail);
  return g_fail ? 1 : 0;
}
