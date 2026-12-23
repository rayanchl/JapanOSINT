/* tests/unit/test_json5.c — contract test for lib/json5.c (json5_to_json).
 *
 * WHAT IS BEING PROTECTED. Rows with `json_lenient=1` read a JavaScript
 * literal (an `var x = [...]` data file, a JSON5 config) by rewriting it to
 * strict JSON before cJSON sees it. The rewrite must change spelling only:
 * every value the page gives comes out the same value, and a body that is not
 * a literal at all (a bot-wall page) must still fail the strict parse, so it
 * stays a failed fetch and never becomes data (rule 1).
 *
 * Built like tests/unit/run.sh builds a unit test: #includes lib/json5.c and
 * links every other object of the tree except main.o and lib/json5.o. */
#include "../../lib/json5.c"
#include "../../third_party/cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;

static void eq(const char *in, const char *want, const char *what) {
  char *got = json5_to_json(in);
  int ok = got && !strcmp(got, want);
  printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) { printf("        in:   %s\n        want: %s\n        got:  %s\n", in, want, got ? got : "(null)"); fails++; }
  free(got);
}

/* The rewrite parses as strict JSON (or, for `want_parse` 0, still does not). */
static void parses(const char *in, int want_parse, const char *what) {
  char *got = json5_to_json(in);
  cJSON *j = got ? cJSON_Parse(got) : NULL;
  int ok = (j != NULL) == want_parse;
  printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) { printf("        got: %s\n", got ? got : "(null)"); fails++; }
  cJSON_Delete(j);
  free(got);
}

int main(void) {
  eq("{\"a\":1,\"b\":[true,null]}", "{\"a\":1,\"b\":[true,null]}", "strict JSON passes through byte for byte");
  eq("{a: 1, $b_2: 'x'}", "{\"a\": 1, \"$b_2\": \"x\"}", "unquoted keys are quoted, single quotes become double");
  eq("['it\\'s', 'say \"hi\"']", "[\"it's\", \"say \\\"hi\\\"\"]", "escaped and embedded quotes keep their text");
  eq("[1, 2, ]", "[1, 2]", "a trailing comma in an array is dropped");
  eq("{a: 1, /* c */ }", "{\"a\": 1}", "a trailing comma before a comment and a brace is dropped");
  eq("[1, // one\n 2]", "[1, 2]", "a line comment is dropped with the whitespace after it");
  eq("[0x1F, .5, 5., +3, -2e3]", "[31, 0.5, 5.0, 3, -2e3]", "hex, bare dots and a plus sign are spelled as JSON numbers");
  eq("[NaN, Infinity, -Infinity, undefined]", "[null, null, null, null]", "values JSON cannot spell become null");
  eq("var data = [{id: 1}];", "[{\"id\": 1}]", "a `var x =` assignment and its semicolon are stripped");
  eq("window.cams = {n: 'a'}", "{\"n\": \"a\"}", "a dotted assignment target is stripped");
  eq("{\"u\":\"http://x/a//b\"}", "{\"u\":\"http://x/a//b\"}", "// inside a double-quoted string is not a comment");
  eq("{s: 'a // b'}", "{\"s\": \"a // b\"}", "// inside a single-quoted string is not a comment");
  eq("['\\x41\\v']", "[\"\\u0041\\u000b\"]", "\\x and \\v escapes become \\u escapes");
  eq("['line\\\nnext']", "[\"linenext\"]", "a line continuation is joined");
  parses("{a: 'x', b: [1, 2,], c: {d: NaN}}", 1, "a JavaScript literal parses after the rewrite");
  parses("<html><body>Access denied</body></html>", 0, "a bot-wall page still fails the strict parse");
  parses("", 0, "an empty body still fails the strict parse");
  char *n = json5_to_json(NULL);
  printf("  %s  NULL input gives NULL\n", n ? "FAIL" : "ok  ");
  if (n) { fails++; free(n); }
  printf(fails ? "%d FAILURES\n" : "test_json5: all ok\n", fails);
  return fails ? 1 : 0;
}
