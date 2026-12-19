/* core/countrygeo_data.h — the shape of the generated tables in
 * core/country_geo.gen.c (tools/gen_country_geo.py). Only core/countrygeo.c
 * reads these; everyone else goes through core/countrygeo.h. */
#ifndef JO_COUNTRYGEO_DATA_H
#define JO_COUNTRYGEO_DATA_H
#include <stdint.h>

typedef struct {
  const char *cc;          /* ISO 3166-1 alpha-2                              */
  const char *a3;          /* ISO 3166-1 alpha-3                              */
  const char *name;        /* GeoNames country name                           */
  const char *sovereign;   /* alpha-2 of the sovereign, "" when self          */
  const char *neighbours;  /* comma list (data/geo/country_neighbours.tsv)    */
  int ring0, nrings;       /* slice of CG_RINGS; nrings 0 = no polygon        */
  int32_t minx, miny, maxx, maxy;   /* bbox, millidegrees                     */
} cg_country_row;

typedef struct { int pt0, npts; } cg_ring;   /* slice of CG_PTS (pairs)      */

extern const cg_country_row CG_COUNTRIES[];
extern const int CG_NCOUNTRIES;
extern const cg_ring CG_RINGS[];
extern const int CG_NRINGS;
extern const int32_t CG_PTS[];   /* lon,lat pairs in millidegrees             */
extern const int CG_NPTS;
#endif
