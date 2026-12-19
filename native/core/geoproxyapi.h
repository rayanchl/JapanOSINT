/* core/geoproxyapi.h — cached external geo proxies (split from w4api):
 * GET /api/geocode(+/reverse) provider fallback chain, /api/plateau/tilesets
 * GraphQL catalog. Both libcurl-backed with a 24h in-proc TTL cache. */
#ifndef JO_GEOPROXYAPI_H
#define JO_GEOPROXYAPI_H
/* /api/geocode: the LOCAL index first (core/localgeo.h: GeoNames, GeoNames
 * postal, MLIT 位置参照情報), then the online Nominatim -> Photon -> GSI cascade.
 * `provider` names which answered ("local:geonames", "nominatim", ...); each
 * local hit also carries `precision` and `dataset`. When the local index was
 * asked and did not answer, the online body says so in `local`
 * ("no_match" | "no_index"). JO_GEOCODE_LOCAL=0 skips the local step. */
char *geoproxy_geocode_forward(const char *q, const char *qAlt);
/* The online cascade alone. camera_geocode_pod keeps it: its JP-box and
 * anchor-distance checks were written for these providers' answers. */
char *geoproxy_geocode_forward_online(const char *q, const char *qAlt);
char *geoproxy_geocode_reverse(double lat, double lon);
char *geoproxy_plateau_tilesets(int lod, int *status);
#endif
