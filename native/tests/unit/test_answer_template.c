/* tests/unit/test_answer_template.c — an answer a source gives for ANY entity
 * is judged not_obtained (2026-12-11; core/answer_template.h,
 * rj_record_shape in core/result_judge.c).
 *
 * The records below are what TELEGRAM_CHANNEL_PREVIEW stored on 2026-12-11
 * for two impossible names (pivot_sweep.py run --impossible): t.me's "Contact
 * @x" page — a Download link carrying a per-request token, and `@<name>`. The
 * judge read a title and a link: DATA, for any word at all.
 *   1. the two answers have the same SHAPE (entity blanked, links dropped);
 *      the token in the Download link does not change it; a real channel's
 *      answer has another shape;
 *   2. with the measured row in the table, osint_rejudge() judges the answer
 *      not_obtained / template — for a THIRD name too, since the shape
 *      blanks the entity (the 2026-12-06 sweep asked it "Toyota");
 *   3. the same records under another source, the template plus one real
 *      record, or no table: data, as before. Only the exact measured answer
 *      is demoted.
 * 2 fails on the old code (no table: the answer was data). */
#include "../../core/result_judge.h"
#include "../../core/answer_template.h"
#include "../../core/osint_dispatch.h"
#include "../../third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}

/* the two records, as stored, for `name` (`tok` stands for the link token) */
static cJSON *tg_items(const char *name, const char *tok, int with_post) {
  char p1[700], p2[700], t2[128];
  snprintf(p1, sizeof p1,
    "{\"title\":\"Download\",\"url\":\"https://telegram.org/dl?tme=%s\","
    "\"id\":\"https://telegram.org/dl?tme=%s\",\"service\":\"Telegram \\u2014 public "
    "channel preview\",\"source_id\":\"TELEGRAM_CHANNEL_PREVIEW\",\"query\":\"%s\","
    "\"endpoint\":\"https://t.me/s/%s\",\"real_fetch\":true}", tok, tok, name, name);
  snprintf(p2, sizeof p2,
    "{\"title\":\"@%s\",\"url\":\"tg://resolve?domain=%s\",\"id\":\"tg://resolve?"
    "domain=%s\",\"other_labels.0\":\"Send Message\",\"service\":\"Telegram \\u2014 "
    "public channel preview\",\"source_id\":\"TELEGRAM_CHANNEL_PREVIEW\",\"query\":"
    "\"%s\",\"endpoint\":\"https://t.me/s/%s\",\"real_fetch\":true}",
    name, name, name, name, name);
  snprintf(t2, sizeof t2, "@%s", name);
  cJSON *a = cJSON_CreateArray();
  const char *titles[2] = { "Download", t2 }, *props[2] = { p1, p2 };
  for (int i = 0; i < 2; i++) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "record_type", "telegram-post");
    cJSON_AddStringToObject(o, "title", titles[i]);
    cJSON_AddStringToObject(o, "properties", props[i]);
    cJSON_AddItemToArray(a, o);
  }
  if (with_post) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "record_type", "telegram-post");
    cJSON_AddStringToObject(o, "title", "VIEW IN TELEGRAM");
    cJSON_AddStringToObject(o, "properties",
      "{\"title\":\"VIEW IN TELEGRAM\",\"url\":\"https://t.me/history/90\","
      "\"other_labels.0\":\"08:48\"}");
    cJSON_AddItemToArray(a, o);
  }
  return a;
}

static cJSON *judge(const char *id, const char *name, cJSON *items) {
  cJSON *rec = cJSON_CreateObject();
  cJSON_AddStringToObject(rec, "key", "0");
  if (id) cJSON_AddStringToObject(rec, "id", id);
  cJSON_AddStringToObject(rec, "entity", name);
  cJSON_AddNumberToObject(rec, "rc", 0);
  cJSON_AddNumberToObject(rec, "hosts", 1);
  cJSON_AddNumberToObject(rec, "hosts_ok", 1);
  cJSON_AddItemToObject(rec, "items", items);
  cJSON *v = osint_rejudge(rec);
  cJSON_Delete(rec);
  return v;
}

static const char *str(const cJSON *o, const char *k) {
  const cJSON *x = cJSON_GetObjectItem(o, k);
  return cJSON_IsString(x) ? x->valuestring : "";
}

int main(void) {
  printf("test_answer_template\n");
  const char *A = "zzqx9nonexistent7q", *B = "qzx7vkw2pmj9tfr4lhyd";

  /* 1. the shape */
  cJSON *va = judge("TELEGRAM_CHANNEL_PREVIEW", A, tg_items(A, "94b825c761fedccbf3_1230270415449997644", 0));
  cJSON *vb = judge("TELEGRAM_CHANNEL_PREVIEW", B, tg_items(B, "81dd30a4e2e10af828_7317311339758495171", 0));
  cJSON *vc = judge("TELEGRAM_CHANNEL_PREVIEW", "history", tg_items("history", "ec87561ef11f76ff01_2937723416692957389", 1));
  char shape[17];
  snprintf(shape, sizeof shape, "%s", str(va, "shape"));
  printf("        shapes: %s / %s / with a post %s\n", shape, str(vb, "shape"), str(vc, "shape"));
  ok(strlen(shape) == 16 && !strcmp(shape, str(vb, "shape")),
     "two impossible names, two link tokens: one shape");
  ok(strcmp(shape, str(vc, "shape")) != 0, "a channel with a post: another shape");
  ok(!strcmp(str(va, "outcome"), "data"), "no table: the template is judged data (as before)");
  cJSON_Delete(va); cJSON_Delete(vb); cJSON_Delete(vc);

  /* 2. the measured row */
  char path[] = "/tmp/jo-answer-template-XXXXXX";
  int fd = mkstemp(path);
  FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
  if (!f) { printf("FAIL    cannot write a table\n"); return 1; }
  fprintf(f, "# test table\nsource_id\trecords\tshape\tmeasured\tevidence\n"
             "TELEGRAM_CHANNEL_PREVIEW\t2\t%s\t2026-12-11\tunit test\n", shape);
  fclose(f);
  answer_template_reload(path);
  ok(answer_template_count() == 1, "the table is read");
  va = judge("TELEGRAM_CHANNEL_PREVIEW", "Toyota", tg_items("Toyota", "a18e6d5c001401a5dc_4128605650795946680", 0));
  printf("        Toyota: %s/%s\n", str(va, "outcome"), str(va, "outcome_why"));
  ok(!strcmp(str(va, "outcome"), "not_obtained") && !strcmp(str(va, "outcome_why"), "template") &&
     cJSON_IsFalse(cJSON_GetObjectItem(va, "success")),
     "the measured answer, for a third name: not_obtained / template, not a success");
  cJSON_Delete(va);

  /* 3. controls */
  va = judge("SOME_OTHER_SOURCE", "Toyota", tg_items("Toyota", "x", 0));
  ok(!strcmp(str(va, "outcome"), "data"), "the same records under another source: data");
  cJSON_Delete(va);
  va = judge("TELEGRAM_CHANNEL_PREVIEW", "history", tg_items("history", "y", 1));
  ok(!strcmp(str(va, "outcome"), "data"), "the template plus a real post: data");
  cJSON_Delete(va);
  va = judge(NULL, "Toyota", tg_items("Toyota", "z", 0));
  ok(!strcmp(str(va, "outcome"), "data"), "a replay without a source id: data");
  cJSON_Delete(va);
  answer_template_reload("/nonexistent/answer-templates.tsv");
  ok(answer_template_count() == 0, "a missing table is an empty one");
  unlink(path);

  printf("test_answer_template: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
