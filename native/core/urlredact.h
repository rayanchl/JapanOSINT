#ifndef JO_URLREDACT_H
#define JO_URLREDACT_H

#include <stddef.h>

/* The one URL redaction for log lines, error strings and replies to
 * non-operators: scheme://host[:port]/path. Userinfo (user:pass@), the query
 * string (keys live there) and the fragment are dropped; an elided query is
 * marked "?..." so a reader knows one was there. A string with no "scheme://"
 * is treated as host/path and cut the same way. Always NUL-terminates `out`
 * (cap >= 1); a result longer than cap is cut and ends in "..." when room
 * allows. Returns out. A NULL url gives "". */
char *url_redact(const char *url, char *out, size_t cap);

/* Buffer size for call sites that redact into a local array. */
#define URL_REDACT_MAX 512

#endif
