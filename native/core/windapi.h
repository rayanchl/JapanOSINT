/* core/windapi.h — GET /api/world/weather/wind: the NOAA GFS 10 m wind field.
 *
 *   no params            → {run, times[], stepHours, source}
 *   ?run=ISO&time=ISO    → {refTime, run, fh, ni, nj, la1, lo1, dx, dy,
 *                           u[], v[]}  (u/v in TENTHS of m/s, rows N→S)
 *
 * Both calls may download from NOMADS (blocking, up to 30 s each): run them
 * OFF the event loop (httpd.c's ob_thread). Returned strings are malloc'd JSON;
 * *status gets the HTTP status to answer with. Thread-safe. */
#ifndef JO_WINDAPI_H
#define JO_WINDAPI_H

#include <stddef.h>

char *windapi_index(int *status);
char *windapi_at(const char *run_iso, const char *time_iso, int *status);

/* GRIB2 decoder entry, exposed for the unit test: decodes UGRD/VGRD (10 m)
 * from a GRIB2 buffer into the JSON body windapi_at returns. NULL + *err on a
 * message this decoder does not read (it refuses rather than misreads). */
char *windapi_grib_to_json(const unsigned char *buf, size_t len,
                           const char *ref_time, const char *run_iso, int fh,
                           char *err, size_t errcap);

#endif
