/* lib/json5.c — see json5.h. A text rewrite from a JavaScript literal to strict
 * JSON; it changes spelling, never content. */
#include "json5.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *b; size_t n, cap; int oom; } j5buf;

static void j5_put(j5buf *o, const char *s, size_t n) {
  if (o->oom) return;
  if (o->n + n + 1 > o->cap) {
    size_t nc = o->cap ? o->cap : 256;
    while (nc < o->n + n + 1) nc *= 2;
    char *nb = realloc(o->b, nc);
    if (!nb) { o->oom = 1; return; }
    o->b = nb; o->cap = nc;
  }
  memcpy(o->b + o->n, s, n);
  o->n += n;
  o->b[o->n] = 0;
}
static void j5_putc(j5buf *o, char c) { j5_put(o, &c, 1); }

static int j5_ident_start(unsigned char c) {
  return isalpha(c) || c == '_' || c == '$' || c >= 0x80;
}
static int j5_ident_char(unsigned char c) {
  return isalnum(c) || c == '_' || c == '$' || c >= 0x80;
}

/* Past whitespace and comments. */
static const char *j5_skip(const char *p) {
  for (;;) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (p[0] == '/' && p[1] == '/') {
      while (*p && *p != '\n') p++;
    } else if (p[0] == '/' && p[1] == '*') {
      const char *e = strstr(p + 2, "*/");
      p = e ? e + 2 : p + strlen(p);
    } else return p;
  }
}

/* `var name =`, `window.name =`, `name =` in front of the value. Returns where
 * the value starts, or `p` unchanged when the text does not open that way. */
static const char *j5_skip_assignment(const char *p) {
  const char *q = j5_skip(p);
  if (*q == '[' || *q == '{') return q;
  const char *s = q;
  static const char *const kw[] = { "var", "let", "const", NULL };
  for (int i = 0; kw[i]; i++) {
    size_t l = strlen(kw[i]);
    if (!strncmp(s, kw[i], l) && (s[l] == ' ' || s[l] == '\t' || s[l] == '\n' || s[l] == '\r')) {
      s = j5_skip(s + l);
      break;
    }
  }
  if (!j5_ident_start((unsigned char)*s)) return p;
  while (j5_ident_char((unsigned char)*s) || *s == '.') s++;
  s = j5_skip(s);
  if (*s != '=' || s[1] == '=') return p;
  s = j5_skip(s + 1);
  return (*s == '[' || *s == '{') ? s : p;
}

/* A single-quoted string starting at `p` (the quote). Emits it double-quoted
 * and returns the position past the closing quote. */
static const char *j5_single(j5buf *o, const char *p) {
  j5_putc(o, '"');
  p++;
  while (*p && *p != '\'') {
    unsigned char c = (unsigned char)*p;
    if (c == '\\' && p[1]) {
      char e = p[1];
      if (e == '\'') { j5_putc(o, '\''); p += 2; }
      else if (e == '\n') { p += 2; }                      /* line continuation */
      else if (e == '\r') { p += (p[2] == '\n') ? 3 : 2; }
      else if (e == 'x' && isxdigit((unsigned char)p[2]) && isxdigit((unsigned char)p[3])) {
        j5_put(o, "\\u00", 4); j5_put(o, p + 2, 2); p += 4;
      }
      else if (e == 'v') { j5_put(o, "\\u000b", 6); p += 2; }
      else if (e == '0' && !isdigit((unsigned char)p[2])) { j5_put(o, "\\u0000", 6); p += 2; }
      else if (strchr("\"\\/bfnrtu", e)) { j5_put(o, p, 2); p += 2; }
      else { j5_putc(o, e); p += 2; }                      /* \a etc: the char itself */
    } else if (c == '"') { j5_put(o, "\\\"", 2); p++; }
    else if (c == '\n') { j5_put(o, "\\n", 2); p++; }
    else if (c == '\r') { j5_put(o, "\\r", 2); p++; }
    else if (c == '\t') { j5_put(o, "\\t", 2); p++; }
    else if (c < 0x20) { char u[8]; snprintf(u, sizeof u, "\\u%04x", c); j5_put(o, u, 6); p++; }
    else { j5_putc(o, (char)c); p++; }
  }
  j5_putc(o, '"');
  return *p == '\'' ? p + 1 : p;
}

/* A number starting at `p` (digit, '.', or a sign followed by one). */
static const char *j5_number(j5buf *o, const char *p) {
  if (*p == '+') p++;
  else if (*p == '-') { j5_putc(o, '-'); p++; }
  if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && isxdigit((unsigned char)p[2])) {
    char *end;
    unsigned long long v = strtoull(p + 2, &end, 16);
    char d[32];
    int n = snprintf(d, sizeof d, "%llu", v);
    j5_put(o, d, (size_t)n);
    return end;
  }
  if (*p == '.') j5_putc(o, '0');
  int seen_dot = 0;
  while (isdigit((unsigned char)*p) || (*p == '.' && !seen_dot)) {
    if (*p == '.') {
      seen_dot = 1;
      j5_putc(o, '.');
      if (!isdigit((unsigned char)p[1])) j5_putc(o, '0');
    } else j5_putc(o, *p);
    p++;
  }
  if (*p == 'e' || *p == 'E') {
    j5_putc(o, *p++);
    if (*p == '+' || *p == '-') j5_putc(o, *p++);
    while (isdigit((unsigned char)*p)) j5_putc(o, *p++);
  }
  return p;
}

char *json5_to_json(const char *in) {
  if (!in) return NULL;
  j5buf o = {0};
  j5_put(&o, "", 0);
  const char *p = j5_skip_assignment(in);
  while (*p && !o.oom) {
    unsigned char c = (unsigned char)*p;
    if (c == '"') {                                   /* already JSON: verbatim */
      const char *s = p++;
      while (*p && *p != '"') { if (*p == '\\' && p[1]) p++; p++; }
      if (*p == '"') p++;
      j5_put(&o, s, (size_t)(p - s));
    } else if (c == '\'') {
      p = j5_single(&o, p);
    } else if (c == '/' && (p[1] == '/' || p[1] == '*')) {
      p = j5_skip(p);
    } else if (c == ',') {
      const char *n = j5_skip(p + 1);
      if (*n == '}' || *n == ']') p = n;              /* trailing comma */
      else { j5_putc(&o, ','); p++; }
    } else if (c == ';') {
      const char *n = j5_skip(p + 1);
      if (!*n) p = n;                                 /* the statement's end */
      else { j5_putc(&o, ';'); p++; }
    } else if (j5_ident_start(c)) {
      const char *s = p;
      while (j5_ident_char((unsigned char)*p)) p++;
      size_t l = (size_t)(p - s);
      const char *n = j5_skip(p);
      if (*n == ':') {
        j5_putc(&o, '"'); j5_put(&o, s, l); j5_putc(&o, '"');
      } else if ((l == 3 && !strncmp(s, "NaN", 3)) ||
                 (l == 8 && !strncmp(s, "Infinity", 8)) ||
                 (l == 9 && !strncmp(s, "undefined", 9))) {
        /* `-Infinity`: the sign was already copied; take it back. */
        if (o.n && o.b[o.n - 1] == '-') o.b[--o.n] = 0;
        j5_put(&o, "null", 4);
      } else {
        j5_put(&o, s, l);                             /* true / false / null / not ours */
      }
    } else if (isdigit(c) || (c == '.' && isdigit((unsigned char)p[1])) ||
               ((c == '+' || c == '-') &&
                (isdigit((unsigned char)p[1]) || (p[1] == '.' && isdigit((unsigned char)p[2]))))) {
      p = j5_number(&o, p);
    } else {
      j5_putc(&o, (char)c);
      p++;
    }
  }
  if (o.oom) { free(o.b); return NULL; }
  return o.b;
}
