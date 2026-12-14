/* core/country_risk.h — one record per country carrying PUBLISHED risk
 * indicators, as their publishers published them, on the country's Natural
 * Earth outline (core/countrygeo), for the country-risk choropleth.
 *
 * Inputs (stored rows, never a hand-entered number):
 *   inform-risk-latest          INFORM Risk (EC JRC), latest published edition:
 *                               INFORM (overall risk), HA (hazard & exposure),
 *                               VU (vulnerability), CC (lack of coping
 *                               capacity), each 0-10;
 *   wb-wgi-governance           World Bank WGI estimates, latest year with a
 *                               value: VA, PV, GE, RQ, RL, CC (approx. -2.5..2.5);
 *   us-state-travel-advisories  U.S. State Department advisory level 1-4.
 *   JO40_JPNAT_MOFA_OVERSEAS_SAFETY_ALL  Japan MOFA 危険情報 (infoType T40):
 *                               per country the NEWEST risk notice, its value
 *                               the highest of riskLevel1-4 it flags (0 = it
 *                               flags none). MOFA names a country by a
 *                               calling-code-shaped number ("0856" Laos,
 *                               "1242" Bahamas, "9007" Russia); it is mapped to
 *                               ISO 3166 through the GeoNames countryInfo
 *                               `phone` column that world-geonames-places
 *                               stores (CC BY 4.0, citable), and ONLY when the
 *                               digits match exactly one country's code. A
 *                               shared code (+1, +7, ...) would need the
 *                               notice's own country name to decide it, and
 *                               that name is Japanese while the stored
 *                               countryInfo names are English, so such notices
 *                               are left unmapped and counted (cr_stats), as
 *                               are codes no country carries ("1000" US
 *                               mainland, "9007") and notices naming several
 *                               countries.
 * Each indicator in the output keeps its value, its year or edition, its
 * publication date, the source id and the uid of the stored row it was read
 * from. There is NO composite score: the indicators measure different things
 * on different scales and no published formula combines them, so the record
 * says so (`composite: null`) instead of inventing one. The map colours by
 * one indicator at a time (default: INFORM risk).
 * A country none of the inputs covers gets no record. */
#ifndef JO_COUNTRY_RISK_H
#define JO_COUNTRY_RISK_H
#include "db.h"
#include "../third_party/cJSON.h"

typedef struct {
  long inform_rows, wgi_rows, advisory_rows;   /* stored rows read           */
  int  countries;                              /* records built              */
  int  unmatched;                              /* rows with no alpha-2       */
  long mofa_rows;                              /* T40 risk notices read      */
  int  mofa_mapped;                            /* notices placed on a country */
  int  mofa_shared_code;                       /* code shared by >1 country  */
  int  mofa_no_code;                           /* code no country carries    */
  int  mofa_multi_country;                     /* notice names >1 country    */
  int  phone_codes;                            /* countryInfo phone codes read */
} cr_stats;

/* GeoJSON Feature array (caller deletes). NULL only on a database error. */
cJSON *cr_build(db_handle *db, cr_stats *st);

#endif
