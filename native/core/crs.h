/* core/crs.h — projected coordinates to WGS84, for a CRS the SOURCE declares.
 *
 * A coordinate whose reference system the publisher states (an ArcGIS query's
 * `outSR=`, a WFS `srsName=`, a dataset's documented 座標系番号) is a REAL
 * conversion, not a guess: this file does that conversion and nothing else.
 * A CRS that is not in the table below is refused (returns 0), never
 * approximated by a neighbour — rule 1: no point is better than a wrong one.
 *
 * Supported (EPSG codes; ArcGIS's 102100/102113 aliases of Web Mercator too):
 *   geographic   4326 WGS84, 4258 ETRS89, 4269 NAD83, 4612 JGD2000,
 *                6668 JGD2011, 4283 GDA94, 7844 GDA2020, 4617 NAD83(CSRS),
 *                4171 RGF93         (x = lon, y = lat; ellipsoid datums
 *                                    within ~2 m of WGS84 at map scale)
 *   web mercator 3857, 900913, 102100, 102113
 *   Japan plane rectangular (平面直角座標系) zones I-XIX:
 *                6669-6687 JGD2011, 2443-2461 JGD2000  (Krüger series, GRS80)
 *   UTM          32601-32660 / 32701-32760 WGS84 N/S, 25828-25838 ETRS89,
 *                26901-26923 NAD83, 6688-6692 JGD2011, 3097-3101 JGD2000
 *   Lambert-93   2154 (RGF93, LCC 2SP)
 *
 * Not supported, deliberately: national grids that need a datum SHIFT
 * (27700 OSGB36: ~100 m; 2056/21781 CH1903), and every US State Plane zone
 * (130+ parameter sets; an ArcGIS layer that serves them is asked for
 * outSR=4326 instead). The datum difference between WGS84 and the GRS80
 * realisations above (ETRS89, NAD83, JGD2011, GDA, RGF93) is under 2 m and
 * is not applied; that is stated, not hidden. */
#ifndef JO_CRS_H
#define JO_CRS_H

/* 1 when `epsg` is in the table above. */
int crs_supported(int epsg);

/* Convert (x = easting / longitude, y = northing / latitude) in `epsg` to
 * WGS84. Returns 1 and fills lat/lon when the CRS is supported, the result is
 * finite and inside the WGS84 range; 0 otherwise (lat/lon untouched).
 *
 * AXIS ORDER: always EASTING first. The Japanese survey convention names the
 * NORTHING "X" (X座標) and the easting "Y"; a caller reading 位置参照情報 or a
 * CALS 平面直角 field passes (Y, X). */
int crs_to_wgs84(int epsg, double x, double y, double *lat, double *lon);

/* The inverse for the Japan zones, for tests and for checking a published
 * pair: WGS84 lat/lon -> zone easting (Y) / northing (X). 1 on success. */
int crs_from_wgs84(int epsg, double lat, double lon, double *x, double *y);

/* EPSG code from a CRS spelling a URL or a dataset uses: "4326",
 * "EPSG:4326", "epsg%3A4326", "urn:ogc:def:crs:EPSG::6677",
 * "http://www.opengis.net/def/crs/EPSG/0/2154", "CRS:84" (-> 4326),
 * "{"wkid":4326}" / "%7B%22wkid%22%3A102100%7D". 0 when unreadable.
 * *latlon_axis is set to 1 when the spelling is an OGC URN/URI for a
 * GEOGRAPHIC CRS, whose axis order is latitude first (WFS 2.0). */
int crs_parse(const char *spelling, int *latlon_axis);

/* Japan plane rectangular zone number (1..19) -> EPSG (JGD2011). 0 if out of
 * range. 位置参照情報 publishes 座標系番号 per row. */
int crs_jgd2011_zone_epsg(int zone);

#endif
