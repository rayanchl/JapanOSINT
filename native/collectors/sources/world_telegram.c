/* collectors/sources/world_telegram.c — public Telegram channel previews
 * (t.me/s/<channel>), read as a scheduled feed.
 *
 * Ported from OSIRIS (osirisai.live, MIT): src/lib/telegram.ts (the parser)
 * and src/app/api/news/route.ts (the channel list). See the OSIRIS licence in
 * the port report. The per-channel ENTITY lookup already exists and is reused,
 * not duplicated: the hpengine pivot on t.me/s/{qn} (TELEGRAM_CHANNEL_PREVIEW) in
 * collectors/pivot/table/hp_people_ident.c. This row is the scheduled half:
 * the OSIRIS channel list, read every few minutes.
 *
 * CHANNELS. OSIRIS's nine, each with the lean and bloc OSIRIS declared for it
 * (a partisan source is labelled as one on every post). $WORLD_TELEGRAM_CHANNELS
 * (read with jo_env) replaces the list: comma-separated `handle` or
 * `handle|Name|Lean|bloc`.
 *
 * WHAT A POST CARRIES. Every field the preview page shows for a post: id,
 * channel, permalink, ISO timestamp (a post without one is dropped, never
 * back-dated), full text, headline (its first line), views, forwarded-from
 * name/link, reply-to text, media kind/count/thumbnail/video URL/duration, and
 * whether the post is a service message. No risk score, no summary: OSIRIS's
 * keyword score is derived, not fetched, and is not stored as a fact.
 *
 * GEOMETRY. A post is placed only when its text names a place on the GeoNames
 * list (world_geotag.inc), labelled properties.geo_basis; otherwise it has none.
 *
 * WINDOW (rule 2, disclosed). Telegram's preview serves ~20 posts a page and
 * links the previous page (data-before). The walk follows it back until a
 * page holds a post older than $WORLD_TELEGRAM_WINDOW_H hours (default 72, the
 * OSIRIS live window) or jo_page_max() pages are read. Anything older is still
 * there and is NOT read by this row: each channel files a
 * collector-truncation-notice saying where the walk stopped and why; the
 * t.me/s/{qn} pivot answers for one channel on demand. */
#include "source.h"
#include "third_party/cJSON.h"
#include "lib/htmlparse.h"
#include "lib/pagewalk.h"
#include "lib/jocore.h"
#include "lib/joenv.h"
#include "world_geotag.inc"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct { char handle[72], name[96], lean[128], bloc[24]; } tg_chan;

static const tg_chan TG_DEFAULT[] = {
  { "Osintdefender", "OSINTdefender", "Global incident OSINT", "independent" },
  { "WarMonitors", "War Monitor", "Global conflict monitor", "independent" },
  { "rybar_in_english", "Rybar", "Russian military OSINT", "russian" },
  { "DDGeopolitics", "DD Geopolitics", "Multipolar / Russian", "russian" },
  { "KyivIndependent_official", "Kyiv Independent", "Ukrainian newsroom", "western" },
  { "QudsNen", "Quds News Network", "Palestinian / Gaza & West Bank", "regional" },
  { "AlMayadeenEnglish", "Al Mayadeen English", "Lebanese / Resistance Axis", "regional" },
  { "intelslava", "Intel Slava Z", "Russian military OSINT", "russian" },
  { "PressTV", "Press TV", "Iranian state broadcaster", "regional" },
};
#define TG_NDEF ((int)(sizeof TG_DEFAULT / sizeof TG_DEFAULT[0]))
#define TG_MAX_CHANNELS 64

static int tg_handle_ok(const char *h) {
  size_t n = strlen(h);
  if (n < 4 || n > 64) return 0;
  for (size_t i = 0; i < n; i++)
    if (!isalnum((unsigned char)h[i]) && h[i] != '_') return 0;
  return 1;
}

static void tg_trim(char *s) {
  size_t n = strlen(s);
  while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
  char *p = s;
  while (*p && isspace((unsigned char)*p)) p++;
  if (p != s) memmove(s, p, strlen(p) + 1);
}

/* The channel list: $WORLD_TELEGRAM_CHANNELS or OSIRIS's defaults. */
static int tg_channels(tg_chan *out, int cap) {
  const char *env = jo_env("WORLD_TELEGRAM_CHANNELS");
  int n = 0;
  if (env && *env) {
    char *dup = strdup(env), *save = NULL;
    for (char *tok = dup ? strtok_r(dup, ",", &save) : NULL; tok && n < cap;
         tok = strtok_r(NULL, ",", &save)) {
      char *f[4] = { tok, NULL, NULL, NULL };
      for (int i = 1; i < 4; i++) {
        char *bar = f[i - 1] ? strchr(f[i - 1], '|') : NULL;
        if (!bar) break;
        *bar = 0; f[i] = bar + 1;
      }
      for (int i = 0; i < 4; i++) if (f[i]) tg_trim(f[i]);
      char *h = f[0];
      if (*h == '@') h++;
      if (!strncmp(h, "https://t.me/s/", 15)) h += 15;
      else if (!strncmp(h, "https://t.me/", 13)) h += 13;
      if (!tg_handle_ok(h)) continue;
      int dupl = 0;
      for (int i = 0; i < n; i++) if (!strcasecmp(out[i].handle, h)) dupl = 1;
      if (dupl) continue;
      const tg_chan *known = NULL;
      for (int i = 0; i < TG_NDEF; i++)
        if (!strcasecmp(TG_DEFAULT[i].handle, h)) known = &TG_DEFAULT[i];
      tg_chan *c = &out[n++];
      memset(c, 0, sizeof *c);
      snprintf(c->handle, sizeof c->handle, "%s", h);
      snprintf(c->name, sizeof c->name, "%s",
               f[1] && *f[1] ? f[1] : known ? known->name : h);
      snprintf(c->lean, sizeof c->lean, "%s",
               f[2] && *f[2] ? f[2] : known ? known->lean
               : "Undeclared (configured via WORLD_TELEGRAM_CHANNELS)");
      const char *b = f[3];
      int bok = b && (!strcmp(b, "western") || !strcmp(b, "russian") ||
                      !strcmp(b, "regional") || !strcmp(b, "independent"));
      snprintf(c->bloc, sizeof c->bloc, "%s",
               bok ? b : known ? known->bloc : "independent");
    }
    free(dup);
  }
  if (n == 0)
    for (int i = 0; i < TG_NDEF && i < cap; i++) out[n++] = TG_DEFAULT[i];
  return n;
}

/* Decode the HTML entities Telegram writes, in place (one pass). */
static void tg_entities(char *s) {
  char *w = s;
  for (const char *r = s; *r;) {
    if (*r == '&') {
      const char *semi = strchr(r, ';');
      if (semi && semi - r <= 10) {
        size_t L = (size_t)(semi - r);
        unsigned long cp = 0; int ok = 0;
        if (r[1] == '#') {
          char *end = NULL;
          cp = (r[2] == 'x' || r[2] == 'X') ? strtoul(r + 3, &end, 16)
                                            : strtoul(r + 2, &end, 10);
          ok = end == semi && cp > 0 && cp <= 0x10ffff;
        } else {
          static const struct { const char *n; unsigned long c; } E[] = {
            {"amp",'&'},{"lt",'<'},{"gt",'>'},{"quot",'"'},{"apos",'\''},
            {"nbsp",' '},{"ndash",0x2013},{"mdash",0x2014},{"hellip",0x2026},
            {"laquo",0xab},{"raquo",0xbb},{"rsquo",0x2019},{"lsquo",0x2018},
            {"ldquo",0x201c},{"rdquo",0x201d}};
          for (size_t i = 0; i < sizeof E / sizeof E[0]; i++)
            if (strlen(E[i].n) == L - 1 && !strncmp(r + 1, E[i].n, L - 1)) {
              cp = E[i].c; ok = 1; break; }
        }
        if (ok) {
          if (cp < 0x80) *w++ = (char)cp;
          else if (cp < 0x800) { *w++ = (char)(0xc0 | (cp >> 6)); *w++ = (char)(0x80 | (cp & 0x3f)); }
          else if (cp < 0x10000) { *w++ = (char)(0xe0 | (cp >> 12)); *w++ = (char)(0x80 | ((cp >> 6) & 0x3f)); *w++ = (char)(0x80 | (cp & 0x3f)); }
          else { *w++ = (char)(0xf0 | (cp >> 18)); *w++ = (char)(0x80 | ((cp >> 12) & 0x3f)); *w++ = (char)(0x80 | ((cp >> 6) & 0x3f)); *w++ = (char)(0x80 | (cp & 0x3f)); }
          r = semi + 1;
          continue;
        }
      }
    }
    *w++ = *r++;
  }
  *w = 0;
}

/* HTML fragment → text: <br> and block tags become newlines, tags go,
 * entities decode, blank runs collapse. malloc'd. */
static char *tg_text(const char *h, size_t n) {
  char *out = malloc(n + 1);
  if (!out) return NULL;
  size_t o = 0;
  for (size_t i = 0; i < n;) {
    if (h[i] == '<') {
      const char *gt = memchr(h + i, '>', n - i);
      if (!gt) break;
      size_t tl = (size_t)(gt - (h + i));
      if ((tl >= 3 && !strncasecmp(h + i + 1, "br", 2)) ||
          (tl >= 2 && (!strncasecmp(h + i + 1, "p", 1) || !strncasecmp(h + i + 1, "/p", 2) ||
                       !strncasecmp(h + i + 1, "div", 3) || !strncasecmp(h + i + 1, "/div", 4) ||
                       !strncasecmp(h + i + 1, "blockquote", 10) || !strncasecmp(h + i + 1, "/blockquote", 11))))
        out[o++] = '\n';
      i += tl + 1;
      continue;
    }
    out[o++] = h[i++];
  }
  out[o] = 0;
  tg_entities(out);
  /* collapse: trim each line, at most one blank line in a row */
  char *w = out; int nl = 2;
  for (char *r = out; *r; r++) {
    if (*r == '\r') continue;
    if (*r == '\n') {
      while (w > out && (w[-1] == ' ' || w[-1] == '\t')) w--;
      if (nl < 2) *w++ = '\n';
      nl++;
      continue;
    }
    if ((*r == ' ' || *r == '\t') && (nl || (w > out && (w[-1] == ' ')))) continue;
    nl = 0; *w++ = *r;
  }
  while (w > out && (w[-1] == '\n' || w[-1] == ' ')) w--;
  *w = 0;
  return out;
}

/* Inner HTML of the div whose class list contains `cls`, nesting respected.
 * Returns a pointer into `post` and sets *len, or NULL. */
static const char *tg_div(const char *post, const char *end, const char *cls,
                          size_t *len) {
  const char *c = post;
  for (;;) {
    c = jo_memmem(c, (size_t)(end - c), cls, strlen(cls));
    if (!c) return NULL;
    /* the match must sit inside a class="…" attribute of a <div */
    const char *lt = c;
    while (lt > post && *lt != '<') lt--;
    if (*lt == '<' && !strncasecmp(lt, "<div", 4)) {
      const char *gt = memchr(c, '>', (size_t)(end - c));
      if (!gt) return NULL;
      int depth = 1;
      for (const char *p = gt + 1; p < end; p++) {
        if (*p != '<') continue;
        if (!strncasecmp(p, "<div", 4)) depth++;
        else if (!strncasecmp(p, "</div>", 6) && --depth == 0) {
          *len = (size_t)(p - (gt + 1));
          return gt + 1;
        }
      }
      return NULL;
    }
    c += strlen(cls);
  }
}

/* attr="value" of the first tag whose text contains `marker`, into out. */
static int tg_attr_after(const char *post, const char *end, const char *marker,
                         const char *attr, char *out, size_t n) {
  out[0] = 0;
  const char *m = jo_memmem(post, (size_t)(end - post), marker, strlen(marker));
  if (!m) return 0;
  const char *lt = m;
  while (lt > post && *lt != '<') lt--;
  const char *gt = memchr(m, '>', (size_t)(end - m));
  if (!gt) return 0;
  size_t tl = (size_t)(gt - lt) + 1;
  char *tag = malloc(tl + 1);
  if (!tag) return 0;
  memcpy(tag, lt, tl); tag[tl] = 0;
  int ok = html_attr(tag, attr, out, n);
  free(tag);
  if (ok) tg_entities(out);
  return ok;
}

static size_t tg_count(const char *p, const char *end, const char *needle) {
  size_t k = 0, nl = strlen(needle);
  for (const char *c = p; (c = jo_memmem(c, (size_t)(end - c), needle, nl)); c += nl) k++;
  return k;
}

/* The first background-image:url('…') after `marker`. */
static void tg_bg(const char *post, const char *end, const char *marker,
                  char *out, size_t n) {
  out[0] = 0;
  const char *m = jo_memmem(post, (size_t)(end - post), marker, strlen(marker));
  if (!m) return;
  const char *gt = memchr(m, '>', (size_t)(end - m));
  const char *u = jo_memmem(m, (size_t)((gt ? gt : end) - m), "background-image:url('", 22);
  if (!u) return;
  u += 22;
  const char *q = memchr(u, '\'', (size_t)(end - u));
  if (!q) return;
  snprintf(out, n, "%.*s", (int)(q - u), u);
}

static time_t tg_iso_epoch(const char *iso) {
  struct tm tm; memset(&tm, 0, sizeof tm);
  if (sscanf(iso, "%d-%d-%dT%d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
             &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 6) return 0;
  tm.tm_year -= 1900; tm.tm_mon -= 1;
  time_t t = timegm(&tm);
  const char *z = iso + 19;
  while (*z == '.' || isdigit((unsigned char)*z)) z++;
  if ((*z == '+' || *z == '-') && strlen(z) >= 6) {
    int sg = *z == '-' ? -1 : 1, hh = atoi(z + 1), mm = atoi(z + 4);
    t -= sg * (hh * 3600 + mm * 60);
  }
  return t;
}

/* Parse one page; emit every post. Returns posts emitted, sets *oldest
 * (epoch of the oldest post seen) and before (the page's data-before). */
static int tg_page(const source_ctx *ctx, intel_sink *sink, const tg_chan *ch,
                   const char *html, time_t *oldest, char *before, size_t bn) {
  int emitted = 0;
  before[0] = 0;
  const char *more = strstr(html, "tme_messages_more");
  if (more) {
    const char *db = strstr(more, "data-before=\"");
    if (db) { db += 13; size_t k = 0;
      while (isdigit((unsigned char)db[k]) && k + 1 < bn) { before[k] = db[k]; k++; }
      before[k] = 0; }
  }
  const char *WRAP = "tgme_widget_message_wrap";
  const char *p = strstr(html, WRAP);
  while (p) {
    const char *next = strstr(p + 1, WRAP);
    const char *end = next ? next : p + strlen(p);

    char post_id[128], dt[64];
    if (!tg_attr_after(p, end, "data-post=\"", "data-post", post_id, sizeof post_id) ||
        !tg_attr_after(p, end, "<time datetime", "datetime", dt, sizeof dt)) {
      p = next; continue;                /* no id or no timestamp: not a post */
    }
    time_t ts = tg_iso_epoch(dt);
    if (ts && (!*oldest || ts < *oldest)) *oldest = ts;

    size_t tl = 0;
    const char *th = tg_div(p, end, "js-message_text", &tl);
    char *text = th ? tg_text(th, tl) : strdup("");
    size_t rl = 0;
    const char *rh = tg_div(p, end, "js-message_reply_text", &rl);
    char *reply = rh ? tg_text(rh, rl) : NULL;
    /* the reply quote sits BEFORE the post text and also carries
     * js-message_text in some layouts: if the text found IS the reply, look
     * again after it. */
    if (rh && th && th <= rh + rl && th >= rh) {
      const char *after = rh + rl;
      size_t tl2 = 0;
      const char *th2 = tg_div(after, end, "js-message_text", &tl2);
      free(text);
      text = th2 ? tg_text(th2, tl2) : strdup("");
    }

    char views[32] = "", fwd_name[160] = "", fwd_url[256] = "",
         thumb[512] = "", video[512] = "", dur[32] = "", author[160] = "";
    const char *v = jo_memmem(p, (size_t)(end - p), "tgme_widget_message_views\">", 27);
    if (v) { v += 27; size_t k = 0;
      while (v[k] && v[k] != '<' && k + 1 < sizeof views) { views[k] = v[k]; k++; }
      views[k] = 0; }
    const char *fw = jo_memmem(p, (size_t)(end - p), "tgme_widget_message_forwarded_from_name", 39);
    if (fw) {
      const char *lt = fw; while (lt > p && *lt != '<') lt--;
      const char *gt = memchr(fw, '>', (size_t)(end - fw));
      if (gt) {
        char tag[600]; size_t L = (size_t)(gt - lt) + 1;
        if (L < sizeof tag) { memcpy(tag, lt, L); tag[L] = 0;
          html_attr(tag, "href", fwd_url, sizeof fwd_url); }
        const char *ce = strstr(gt, "</");
        if (ce && ce < end) {
          char *nm = tg_text(gt + 1, (size_t)(ce - gt - 1));
          if (nm) { snprintf(fwd_name, sizeof fwd_name, "%s", nm); free(nm); }
        }
      }
    }
    const char *au = jo_memmem(p, (size_t)(end - p), "tgme_widget_message_from_author", 31);
    if (au) {
      const char *gt = memchr(au, '>', (size_t)(end - au));
      const char *ce = gt ? strstr(gt, "</") : NULL;
      if (ce && ce < end) {
        char *nm = tg_text(gt + 1, (size_t)(ce - gt - 1));
        if (nm) { snprintf(author, sizeof author, "%s", nm); free(nm); }
      }
    }
    size_t photos = tg_count(p, end, "tgme_widget_message_photo_wrap");
    size_t videos = tg_count(p, end, "tgme_widget_message_video_thumb");
    const char *pa = jo_memmem(p, (size_t)(end - p), "tgme_widget_message_photo_wrap", 30);
    const char *va = jo_memmem(p, (size_t)(end - p), "tgme_widget_message_video_thumb", 31);
    int lead_video = videos && (!pa || (va && va < pa));
    if (photos || videos)
      tg_bg(p, end, lead_video ? "tgme_widget_message_video_thumb"
                               : "tgme_widget_message_photo_wrap", thumb, sizeof thumb);
    if (lead_video) {
      tg_attr_after(p, end, "<video", "src", video, sizeof video);
      /* Telegram's own CDN only: a src anywhere else is not theirs. */
      if (video[0] && !strstr(video, "telesco.pe/") && !strstr(video, "cdn-telegram.org/"))
        video[0] = 0;
      const char *d = jo_memmem(p, (size_t)(end - p), "message_video_duration", 22);
      const char *gt = d ? memchr(d, '>', (size_t)(end - d)) : NULL;
      if (gt) { size_t k = 0; gt++;
        while (gt[k] && gt[k] != '<' && k + 1 < sizeof dur) { dur[k] = gt[k]; k++; }
        dur[k] = 0; tg_trim(dur); }
    }
    int service = jo_memmem(p, (size_t)(end - p), "service_message", 15) != NULL;

    /* Headline: the first line that carries text, clipped on a UTF-8
     * boundary. The whole text is the body, unclipped. */
    char headline[400] = "";
    for (const char *l = text; l && *l;) {
      const char *e = strchr(l, '\n');
      size_t L = e ? (size_t)(e - l) : strlen(l);
      if (L) { snprintf(headline, sizeof headline, "%.*s", (int)(L < 399 ? L : 399), l);
               jo_utf8_trunc(headline, 300); break; }
      l = e ? e + 1 : NULL;
    }

    char link[200];
    snprintf(link, sizeof link, "https://t.me/%s", post_id);
    cJSON *pr = cJSON_CreateObject();
    cJSON_AddStringToObject(pr, "post_id", post_id);
    cJSON_AddStringToObject(pr, "channel", ch->handle);
    cJSON_AddStringToObject(pr, "channel_name", ch->name);
    cJSON_AddStringToObject(pr, "lean", ch->lean);
    cJSON_AddStringToObject(pr, "bloc", ch->bloc);
    cJSON_AddStringToObject(pr, "lean_declared_by", "OSIRIS channel list (or WORLD_TELEGRAM_CHANNELS)");
    cJSON_AddStringToObject(pr, "url", link);
    cJSON_AddStringToObject(pr, "published", dt);
    cJSON_AddStringToObject(pr, "text", text ? text : "");
    if (views[0]) cJSON_AddStringToObject(pr, "views", views);
    if (author[0]) cJSON_AddStringToObject(pr, "author", author);
    if (fwd_name[0]) cJSON_AddStringToObject(pr, "forwarded_from", fwd_name);
    if (fwd_url[0]) cJSON_AddStringToObject(pr, "forwarded_from_url", fwd_url);
    if (reply && *reply) cJSON_AddStringToObject(pr, "reply_to_text", reply);
    if (photos || videos) {
      cJSON_AddStringToObject(pr, "media_kind", lead_video ? "video" : "photo");
      cJSON_AddNumberToObject(pr, "media_count", (double)(photos + videos));
      cJSON_AddNumberToObject(pr, "photo_count", (double)photos);
      cJSON_AddNumberToObject(pr, "video_count", (double)videos);
      if (thumb[0]) cJSON_AddStringToObject(pr, "media_thumb", thumb);
      if (video[0]) cJSON_AddStringToObject(pr, "media_video", video);
      if (dur[0]) cJSON_AddStringToObject(pr, "media_duration", dur);
    }
    if (service) cJSON_AddBoolToObject(pr, "service_message", 1);
    char *pj = cJSON_PrintUnformatted(pr);
    cJSON_Delete(pr);

    char tags[256];
    snprintf(tags, sizeof tags,
             "[\"telegram\",\"social\",\"news\",\"channel:%.64s\",\"bloc:%.20s\"]",
             ch->handle, ch->bloc);
    intel_item it = {0};
    it.remote_key = post_id;
    it.title = headline[0] ? headline : (photos || videos ? "(media post)" : post_id);
    it.body = text;
    it.summary = text;
    it.link = link;
    it.author = ch->name;
    it.published_at = dt;
    it.record_type = "telegram-post";
    it.properties_json = pj ? pj : "{}";
    it.tags_json = tags;
    if (sink->emit(sink, &it) >= 0) emitted++;
    free(pj);
    free(text);
    free(reply);
    (void)ctx;
    p = next;
  }
  return emitted;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  tg_chan chans[TG_MAX_CHANNELS];
  int nch = tg_channels(chans, TG_MAX_CHANNELS);
  long window_h = jo_env_long("WORLD_TELEGRAM_WINDOW_H", 72, 1, 24L * 365);
  int page_max = jo_page_max(NULL);
  time_t cutoff = time(NULL) - (time_t)window_h * 3600;

  world_geotag_sink g;
  world_geotag_sink_init(&g, ctx, sink);
  int total = 0, failed = 0;
  for (int i = 0; i < nch; i++) {
    if (ctx->cancel && *ctx->cancel) break;
    const tg_chan *ch = &chans[i];
    char url[256], before[32] = "";
    int pages = 0, n = 0, chan_failed = 0;
    time_t oldest = 0;
    for (;;) {
      if (before[0]) snprintf(url, sizeof url, "https://t.me/s/%.64s?before=%.20s", ch->handle, before);
      else           snprintf(url, sizeof url, "https://t.me/s/%.64s", ch->handle);
      char *html = jo_get(ctx, url, NULL, "world-telegram");
      pages++;
      if (!html) { chan_failed = 1; break; }
      /* A 200 that is not a channel preview (a renamed or private channel
       * answers with the t.me landing page) is a failed fetch, not an empty
       * channel (rule 1). */
      if (!strstr(html, "tgme_channel_info") && !strstr(html, "tgme_widget_message")) {
        fprintf(stderr, "[world-telegram] %s: 200 but no channel preview\n", ch->handle);
        free(html); chan_failed = 1; break;
      }
      char nb[32];
      n += tg_page(ctx, &g.base, ch, html, &oldest, nb, sizeof nb);
      free(html);
      if (!nb[0]) break;                                  /* channel's start */
      if (oldest && oldest < cutoff) {                    /* window reached  */
        char q[128], why[256];
        snprintf(q, sizeof q, "channel:%.64s", ch->handle);
        snprintf(why, sizeof why, "live window: posts older than %ld h are not "
                 "read (older history continues before post %s)", window_h, nb);
        jo_truncation_notice(sink, ctx->source_id, q, n, -1, why,
          "raise WORLD_TELEGRAM_WINDOW_H, or pivot on the channel with the "
          "t.me/s/{qn} source for its history");
        break;
      }
      if (pages >= page_max) {
        char q[128];
        snprintf(q, sizeof q, "channel:%.64s", ch->handle);
        jo_truncation_notice(sink, ctx->source_id, q, n, -1,
          "page ceiling reached inside the live window",
          "raise JO_PAGE_MAX");
        break;
      }
      snprintf(before, sizeof before, "%s", nb);
    }
    fprintf(stderr, "[world-telegram] %s: %d post(s), %d page(s)%s\n",
            ch->handle, n, pages, chan_failed ? " (fetch failed)" : "");
    if (chan_failed && n == 0) failed++;
    total += n;
  }
  fprintf(stderr, "[world-telegram] %d post(s) from %d channel(s); %d placed by a "
          "place name; %d channel(s) failed\n", total, nch, g.tagged, failed);
  return (failed && total == 0) ? -1 : 0;
}

static const source_def world_telegram_def = {
  .id = "world-telegram", .collector = "social",
  .name = "Telegram OSINT channels (public previews)",
  .name_ja = "Telegram OSINT チャンネル (公開プレビュー)",
  .update_interval_sec = 180, .run = run,
  .category = "social", .type = "scraped", .url = "https://t.me/s/",
  .description = "Public Telegram channel previews (t.me/s/<channel>) for the "
    "OSIRIS channel list (OSINTdefender, War Monitor, Rybar, DD Geopolitics, "
    "Kyiv Independent, Quds News Network, Al Mayadeen English, Intel Slava Z, "
    "Press TV; override with WORLD_TELEGRAM_CHANNELS), every post in a 72 h "
    "live window with its text, views, forwards, replies and media, each "
    "labelled with the channel's declared lean. Posts naming a place are put "
    "on the map at that place (geo_basis says so).",
  .license = "Public channel content, (c) the channel owners; parser ported "
    "from OSIRIS (MIT)",
  .layer = NULL, .free_tier = 1,
};
REGISTER_SOURCE(world_telegram_def)
