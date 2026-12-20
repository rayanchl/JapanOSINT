/* tests/unit/test_entity_type_lists.c — the entity-type vocabulary is spelled
 * in three places, and they must be the SAME set (audit U8, 2026-12-12):
 *
 *   core/prompts.c                       ENTITY_TYPES_PROMPT (what the model is told)
 *   grammars/entity_extraction.gbnf      etype ::= ...       (what extraction may write)
 *   grammars/osint_analysis.schema.json  entities[].type.enum (what analysis may write)
 *
 * A type in the prompt but not in a grammar is one the model is asked for and
 * can never write; a type in a grammar but not in the prompt is one it is
 * never told about. test_route_types checks the routing label types are in
 * all three; this checks the three agree with each other. Offline, files only. */
#include "third_party/cJSON.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXT 128
typedef struct { char t[MAXT][32]; int n; } tset;

static char *slurp(const char *rel) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", JO_REPO_ROOT, rel);
  FILE *f = fopen(path, "r");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *b = malloc((size_t)n + 1);
  if (b) { n = (long)fread(b, 1, (size_t)n, f); b[n] = 0; }
  fclose(f);
  return b;
}

static void add(tset *s, const char *p, size_t len) {
  if (!len || len >= sizeof s->t[0]) return;
  for (int i = 0; i < s->n; i++)
    if (strlen(s->t[i]) == len && !strncmp(s->t[i], p, len)) return;
  assert(s->n < MAXT);
  memcpy(s->t[s->n], p, len);
  s->t[s->n][len] = 0;
  s->n++;
}

static int has(const tset *s, const char *t) {
  for (int i = 0; i < s->n; i++) if (!strcmp(s->t[i], t)) return 1;
  return 0;
}

static int is_tok(char c) { return (c >= 'a' && c <= 'z') || c == '_'; }

/* "- CORE: email, ip, ...\n" lines inside ENTITY_TYPES_PROMPT's literal */
static void from_prompt(tset *s, char *src) {
  char *p = strstr(src, "ENTITY_TYPES_PROMPT =");
  assert(p && "ENTITY_TYPES_PROMPT not found in core/prompts.c");
  char *end = strchr(p, ';');
  assert(end);
  *end = 0;
  while ((p = strstr(p, "\"- ")) != NULL) {
    char *colon = strchr(p, ':');
    char *eol = strstr(p, "\\n\"");
    if (!colon || !eol || colon > eol) { p += 3; continue; }
    for (char *q = colon + 1; q < eol; ) {
      while (q < eol && !is_tok(*q)) q++;
      char *b = q;
      while (q < eol && is_tok(*q)) q++;
      add(s, b, (size_t)(q - b));
    }
    p = eol;
  }
}

/* etype ::= "\"" ("email" | "ip" | ...) "\"" */
static void from_gbnf(tset *s, char *g) {
  char *p = strstr(g, "\netype ::=");
  assert(p && "etype rule not found in entity_extraction.gbnf");
  char *eol = strchr(p + 1, '\n');
  if (eol) *eol = 0;
  p = strchr(p, '(');
  assert(p);
  while ((p = strchr(p, '"')) != NULL) {
    char *b = p + 1, *e = strchr(b, '"');
    if (!e) break;
    if (e > b && is_tok(*b)) add(s, b, (size_t)(e - b));
    p = e + 1;
  }
}

static void from_schema(tset *s, const char *js) {
  cJSON *j = cJSON_Parse(js);
  assert(j);
  const cJSON *en = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(
      cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(j, "properties"),
      "entities"), "items"), "properties"), "type"), "enum");
  assert(cJSON_IsArray(en) && "entities[].type.enum not found in the schema");
  const cJSON *e;
  cJSON_ArrayForEach(e, en)
    if (cJSON_IsString(e)) add(s, e->valuestring, strlen(e->valuestring));
  cJSON_Delete(j);
}

static int same(const char *an, const tset *a, const char *bn, const tset *b) {
  int ok = 1;
  for (int i = 0; i < a->n; i++)
    if (!has(b, a->t[i])) { printf("  FAIL  %s has \"%s\", %s does not\n", an, a->t[i], bn); ok = 0; }
  for (int i = 0; i < b->n; i++)
    if (!has(a, b->t[i])) { printf("  FAIL  %s has \"%s\", %s does not\n", bn, b->t[i], an); ok = 0; }
  return ok;
}

int main(void) {
  char *src = slurp("native/core/prompts.c");
  char *g = slurp("grammars/entity_extraction.gbnf");
  char *js = slurp("grammars/osint_analysis.schema.json");
  assert(src && g && js);
  tset p = {0}, gb = {0}, sc = {0};
  from_prompt(&p, src);
  from_gbnf(&gb, g);
  from_schema(&sc, js);
  printf("  prompt %d, grammar %d, schema %d types\n", p.n, gb.n, sc.n);
  assert(p.n > 20 && gb.n > 20 && sc.n > 20);
  int ok = same("prompt", &p, "grammar", &gb) & same("prompt", &p, "schema", &sc);
  free(src); free(g); free(js);
  if (!ok) { printf("test_entity_type_lists: FAILED\n"); return 1; }
  printf("test_entity_type_lists: ok\n");
  return 0;
}
