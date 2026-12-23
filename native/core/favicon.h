/* core/favicon.h — a host's own icon, fetched by the server for the search
 * run view (GET /api/search/icon?host=).
 *
 * Why the server and not the browser: a page that loads
 * https://<host>/favicon.ico, or a third-party favicon service, tells that
 * host (or the service) which sources a search touched. The server already
 * talked to the host during the run; asking it once more for its icon leaks
 * nothing new.
 *
 * What it does: https://<host>/favicon.ico, else the first <link rel="…icon…">
 * of https://<host>/, through http_request_strict() (the strict SSRF ruleset:
 * no loopback, private, link-local or metadata destination, every hop
 * re-checked; the User-Agent from core/host_agents.def as for every request),
 * a 10 s timeout and a 256 KiB cap on an icon (2 MiB on the home page read
 * for its <link>): media reads, not a source's response. Only a raster image recognised by its first bytes (ICO, PNG, GIF,
 * JPEG, WebP) is an icon; SVG is refused (it can carry script when opened on
 * our origin). The answer — icon or none — is cached in memory, bounded:
 * FAVICON_CACHE_MAX hosts, an icon for 24 h, "none" for 6 h, a failed fetch
 * for 10 min.
 *
 * favicon_valid_host(): 1 for a plain DNS name (letters, digits, '-', '.';
 *   at least one dot; no IP literal, no port, no "localhost"), else 0.
 * favicon_get(): 200 and *out (malloc'd, caller frees) + its content type;
 *   404 when the host has no icon or it could not be fetched; 400 for a host
 *   favicon_valid_host() refuses. */
#ifndef JO_FAVICON_H
#define JO_FAVICON_H

#include <stddef.h>

#define FAVICON_CACHE_MAX 512
#define FAVICON_MAX_BYTES (256 * 1024)
#define FAVICON_PAGE_MAX_BYTES (2 * 1024 * 1024)  /* the home page, for its <link> */

int favicon_valid_host(const char *host);
int favicon_get(const char *host, unsigned char **out, size_t *len,
                char *ctype, size_t ctype_n);

/* The content type of an icon body by its first bytes, or NULL when it is not
 * one we serve. Public for the unit test. */
const char *favicon_sniff(const unsigned char *b, size_t n);

/* The href of the first <link> whose rel names an icon, or 0. Public for the
 * unit test. */
int favicon_link_href(const char *html, char *out, size_t n);

#endif
