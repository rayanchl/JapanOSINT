/* lib/sgp4.h — SGP4/SDP4 satellite propagator (Vallado "Revisiting Spacetrack
 * Report #3", WGS-72), the canonical algorithm satellite.js ports. Powers
 * satellite-tracking: CelesTrak TLE → ECI → geodetic lat/lon/alt.
 *
 * SCOPE: both branches. Near-Earth SGP4 (period < 225 min) and, since
 * 2026-12-13, the deep-space branch SDP4 (period >= 225 min: GEO, QZSS,
 * Himawari, GPS, Molniya) with the lunar-solar secular and periodic terms and
 * the 12 h / 24 h resonance integrator. Until then a deep-space element set
 * was flagged and never positioned. `deep` now only says which branch ran. */
#ifndef JO_SGP4_H
#define JO_SGP4_H

/* What sgp4_propagate() returns when it does not return 0. The numbers are the
 * reference implementation's own error codes, so a caller can say WHY an object
 * was not positioned instead of dropping it. */
#define SGP4_OK              0
#define SGP4_ERR_MEAN_ELTS   1   /* mean eccentricity outside [0,1) after drag */
#define SGP4_ERR_MEAN_MOTION 2   /* mean motion <= 0 */
#define SGP4_ERR_PERT_ELTS   3   /* perturbed eccentricity outside [0,1] */
#define SGP4_ERR_SEMILATUS   4   /* semi-latus rectum < 0 */
#define SGP4_ERR_DECAYED     6   /* radius below the surface: the object has decayed */
#define SGP4_ERR_RECORD     (-1) /* the record was never initialised (twoline failed) */
#define SGP4_ERR_NONFINITE  (-2) /* the arithmetic left the reals (NaN / inf) */

/* One line for a notice or a log: what a non-zero sgp4_propagate() code means. */
const char *sgp4_strerror(int code);

typedef struct {
  int    error, deep;
  int    irez;               /* deep space: 0 none, 1 synchronous (24 h), 2 half-day (12 h) */
  double jdsatepoch;
  /* sgp4init-derived (near-earth) */
  double no, a, ecco, inclo, nodeo, argpo, mo, bstar;
  double aycof, con41, cc1, cc4, cc5, d2, d3, d4, delmo, eta, argpdot,
         omgcof, sinmao, t2cof, t3cof, t4cof, t5cof, x1mth2, x7thm1,
         mdot, nodedot, xlcof, xmcof, nodecf, gsto, isimp;
  /* deep space: lunar-solar periodic coefficients (dscom) */
  double e3, ee2, se2, se3, sgh2, sgh3, sgh4, sh2, sh3, si2, si3,
         sl2, sl3, sl4, xgh2, xgh3, xgh4, xh2, xh3, xi2, xi3,
         xl2, xl3, xl4, zmol, zmos;
  /* deep space: secular rates and resonance terms (dsinit) */
  double dedt, didt, dmdt, dnodt, domdt, del1, del2, del3, xfact, xlamo,
         d2201, d2211, d3210, d3222, d4410, d4422, d5220, d5232, d5421, d5433;
} sgp4_rec;

/* Parse the two TLE lines (69-char standard) and initialise the propagator
 * (either branch). Returns 0 on success, -1 on lines too short to hold the
 * fields or a mean motion that is not positive (r->error is then non-zero). */
int sgp4_twoline(const char *l1, const char *l2, sgp4_rec *r);

/* Propagate `min` minutes past epoch → TEME position (km) + velocity
 * (km/s). Returns 0 on success, else one of the SGP4_ERR_* codes above; pos and
 * vel are then not a position and must not be used. The record is not
 * modified: the deep-space resonance integrator restarts from the epoch on
 * every call, which is what the reference does whenever time runs back toward
 * the epoch, so the answer does not depend on the order of calls and one
 * record may be shared between threads. */
int sgp4_propagate(const sgp4_rec *r, double min, double pos[3], double vel[3]);

/* 1 if `line` is 69 columns and its column-69 digit is the modulo-10 checksum
 * of the 68 before it (digits count their value, '-' counts 1). A line that
 * fails was damaged in transit: its fields are not the publisher's. */
int sgp4_tle_checksum_ok(const char *line);

/* Greenwich mean sidereal time (rad) for a Julian date. */
double sgp4_gstime(double jdut1);

/* TEME/ECI position (km) + gmst (rad) → geodetic. lon/lat in DEGREES,
 * alt in km (matches satellite.js eciToGeodetic+degreesLong/Lat). */
void sgp4_geodetic(const double pos[3], double gmst,
                   double *lon_deg, double *lat_deg, double *alt_km);

/* Julian date of a TLE epoch (full year, fractional day-of-year). */
double sgp4_jday_epoch(int year, double days);

#endif
