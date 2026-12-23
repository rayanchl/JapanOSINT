/* tests/unit/test_favicon.c — the search run view's host icon (core/favicon.h).
 *
 *   1. only a plain DNS name is a host we fetch: no IP literal, port,
 *      userinfo, path, "localhost" or empty label (the SSRF floor is
 *      http_request_strict's; this is the shape check before it);
 *   2. an icon is a raster image by its first bytes; SVG and HTML are not;
 *   3. the <link rel=icon> scan takes icon / shortcut icon /
 *      apple-touch-icon and skips mask-icon and stylesheets;
 *   4. a refused host answers 400 without touching the network.
 * No network, no database. */
#include "../../core/favicon.c"

#include <assert.h>

int main(void) {
  /* 1 */
  assert(favicon_valid_host("www.reddit.com"));
  assert(favicon_valid_host("repo.example.ac.jp"));
  assert(favicon_valid_host("xn--fiq228c.jp"));
  assert(!favicon_valid_host(""));
  assert(!favicon_valid_host(NULL));
  assert(!favicon_valid_host("localhost"));
  assert(!favicon_valid_host("a.localhost"));
  assert(!favicon_valid_host("127.0.0.1"));
  assert(!favicon_valid_host("10.0.0.8"));
  assert(!favicon_valid_host("[::1]"));
  assert(!favicon_valid_host("example.com:8080"));
  assert(!favicon_valid_host("user@example.com"));
  assert(!favicon_valid_host("example.com/x"));
  assert(!favicon_valid_host("intranet"));
  assert(!favicon_valid_host("a..b.com"));
  assert(!favicon_valid_host(".example.com"));

  /* 2 */
  const unsigned char ico[] = { 0, 0, 1, 0, 1, 0 };
  const unsigned char png[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0 };
  const unsigned char jpg[] = { 0xFF, 0xD8, 0xFF, 0xE0 };
  assert(!strcmp(favicon_sniff(ico, sizeof ico), "image/x-icon"));
  assert(!strcmp(favicon_sniff(png, sizeof png), "image/png"));
  assert(!strcmp(favicon_sniff((const unsigned char *)"GIF89a..", 8), "image/gif"));
  assert(!strcmp(favicon_sniff(jpg, sizeof jpg), "image/jpeg"));
  assert(!strcmp(favicon_sniff((const unsigned char *)"RIFF\0\0\0\0WEBPVP8 ", 16), "image/webp"));
  assert(!favicon_sniff((const unsigned char *)"<svg xmlns=", 11));
  assert(!favicon_sniff((const unsigned char *)"<!DOCTYPE html>", 15));
  assert(!favicon_sniff(NULL, 0));

  /* 3 */
  char href[256];
  assert(favicon_link_href(
    "<html><head><link rel=\"stylesheet\" href=\"/a.css\">"
    "<link rel=\"mask-icon\" href=\"/m.svg\">"
    "<LINK REL='shortcut icon' HREF='/static/fav.ico'></head>", href, sizeof href));
  assert(!strcmp(href, "/static/fav.ico"));
  assert(favicon_link_href("<link href=\"https://cdn.example/t.png\" rel=\"apple-touch-icon\">",
                           href, sizeof href));
  assert(!strcmp(href, "https://cdn.example/t.png"));
  assert(!favicon_link_href("<link rel=\"preload\" href=\"/x\"><linkage rel=icon href=/y>",
                            href, sizeof href));
  assert(!favicon_link_href("<p>no head</p>", href, sizeof href));

  /* 4 */
  unsigned char *b = (unsigned char *)"x"; size_t bl = 9; char ct[24] = "x";
  assert(favicon_get("127.0.0.1", &b, &bl, ct, sizeof ct) == 400);
  assert(b == NULL && bl == 0 && ct[0] == 0);

  printf("test_favicon: ok\n");
  return 0;
}
