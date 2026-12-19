/* lib/sgp4.c — Vallado SGP4/SDP4 (WGS-72), near-Earth and deep space.
 * Condensed from the public-domain reference of "Revisiting Spacetrack Report
 * #3" (Vallado, Crawford, Hujsak, Kelso, AIAA 2006-6753; the same algorithm
 * satellite.js implements). The deep-space branch (dscom, dsinit, dspace,
 * dpper below, 2026-12-13) is a port of that reference's routines of the same
 * names, constants and operation order kept so the published verification
 * output (SGP4-VER.TLE / tcppver.out) is reproduced: tests/unit/test_sgp4.c.
 * See header for scope. */
#include "sgp4.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#define PI 3.14159265358979323846
#define TWOPI (2.0 * PI)
#define DEG2RAD (PI / 180.0)

/* The reference has two operation modes: 'a' (AFSPC: the 1970-based sidereal
 * time at epoch, and node angles kept in [0, 2pi) inside the Lyddane branch)
 * and 'i' (improved), which is also satellite.js's default. Measured
 * 2026-12-13 against all 700 rows of the published tcppver.out: 'i' reproduces
 * every row to the file's print precision (1e-7 km); 'a' does too except
 * satellite 23599 (the low-inclination Lyddane case), which it puts up to
 * 0.96 km away between t=420 and t=720 min. So 'i' is what runs; 'a' stays
 * buildable (-DSGP4_AFSPC=1) because that comparison is how this was decided. */
#ifndef SGP4_AFSPC
#define SGP4_AFSPC 0
#endif

/* WGS-72 (satellite.js default gravity model) */
static const double RE = 6378.135;
static const double XKE = 0.0743669161331734132;   /* 60/sqrt(RE^3/MU) */
static const double J2 = 0.001082616;
static const double J4 = -0.00000165597;
static const double J3OJ2 = -0.00000253881 / 0.001082616;

/* Earth rotation, rad/min (7.29211514668855e-5 rad/s). */
static const double RPTIM = 4.37526908801129966e-3;
/* Solar and lunar mean motions (rad/min) and eccentricities. */
static const double ZNS = 1.19459e-5, ZES = 0.01675;
static const double ZNL = 1.5835218e-4, ZEL = 0.05490;

const char *sgp4_strerror(int code) {
  switch (code) {
    case SGP4_OK:              return "propagated";
    case SGP4_ERR_MEAN_ELTS:   return "mean eccentricity left [0,1) (drag term over this element set's age)";
    case SGP4_ERR_MEAN_MOTION: return "mean motion is not positive";
    case SGP4_ERR_PERT_ELTS:   return "perturbed eccentricity left [0,1]";
    case SGP4_ERR_SEMILATUS:   return "semi-latus rectum is negative";
    case SGP4_ERR_DECAYED:     return "radius is below the Earth's surface (decayed)";
    case SGP4_ERR_RECORD:      return "element set could not be initialised";
    case SGP4_ERR_NONFINITE:   return "propagation did not give a finite position";
    default:                   return "unknown propagator error";
  }
}

int sgp4_tle_checksum_ok(const char *line) {
  if (!line || strlen(line) != 69) return 0;
  int sum = 0;
  for (int i = 0; i < 68; i++) {
    if (line[i] >= '0' && line[i] <= '9') sum += line[i] - '0';
    else if (line[i] == '-') sum += 1;
  }
  return line[68] >= '0' && line[68] <= '9' && sum % 10 == line[68] - '0';
}

double sgp4_jday_epoch(int year, double days) {
  /* Jan 0.0 of `year` (jday of year-1 Dec 31 12h) + days. */
  int y = year - 1;
  /* Fliegel-Van Flandern for 1 January: the month term is 367*(M-2+12)/12 =
   * 367*11/12 = 336. It read 367*1/12 = 30 until 2026-11-16, which put every
   * TLE epoch 306 days early, so every satellite was propagated 306 days too
   * far (tests/unit/test_sgp4.c, Vallado's reference vectors). */
  long jd = 1461L * (y + 4800) / 4 + 367L * 11 / 12     /* month=1 */
          - 3L * ((y + 4900) / 100) / 4 + 1 - 32075;    /* day=1 */
  return (double)jd - 0.5 + (days - 1.0);
}

double sgp4_gstime(double jdut1) {
  double tut1 = (jdut1 - 2451545.0) / 36525.0;
  double t = -6.2e-6 * tut1 * tut1 * tut1
           + 0.093104 * tut1 * tut1
           + (876600.0 * 3600.0 + 8640184.812866) * tut1
           + 67310.54841;
  t = fmod(t * DEG2RAD / 240.0, TWOPI);
  if (t < 0.0) t += TWOPI;
  return t;
}

static double tlefield(const char *line, int a, int b) { /* cols [a,b] 1-based */
  char buf[32]; int n = 0;
  for (int i = a - 1; i < b && line[i]; i++) buf[n++] = line[i];
  buf[n] = 0;
  return atof(buf);
}

/* ---- deep space: dscom. The lunar and solar geometry at the epoch and the
 * coefficients both dsinit (secular rates) and dpper (periodics) are built
 * from. `epoch` is days since 1950 Jan 0.0 UTC. ---- */
typedef struct {
  double sinim, cosim, em, emsq, nm;
  double s1, s2, s3, s4, s5, ss1, ss2, ss3, ss4, ss5;
  double sz1, sz3, sz11, sz13, sz21, sz23, sz31, sz33;
  double z1, z3, z11, z13, z21, z23, z31, z33;
} sgp4_dscom;

static void dscom(double epoch, double ep, double argpp, double tc,
                  double inclp, double nodep, double np,
                  sgp4_rec *r, sgp4_dscom *o) {
  const double c1ss = 2.9864797e-6, c1l = 4.7968065e-7;
  const double zsinis = 0.39785416, zcosis = 0.91744867;
  const double zcosgs = 0.1945905, zsings = -0.98088458;

  double nm = np, em = ep;
  double snodm = sin(nodep), cnodm = cos(nodep);
  double sinomm = sin(argpp), cosomm = cos(argpp);
  double sinim = sin(inclp), cosim = cos(inclp);
  double emsq = em * em;
  double betasq = 1.0 - emsq;
  double rtemsq = sqrt(betasq);

  /* lunar-solar terms */
  double day = epoch + 18261.5 + tc / 1440.0;
  double xnodce = fmod(4.5236020 - 9.2422029e-4 * day, TWOPI);
  double stem = sin(xnodce), ctem = cos(xnodce);
  double zcosil = 0.91375164 - 0.03568096 * ctem;
  double zsinil = sqrt(1.0 - zcosil * zcosil);
  double zsinhl = 0.089683511 * stem / zsinil;
  double zcoshl = sqrt(1.0 - zsinhl * zsinhl);
  double gam = 5.8351514 + 0.0019443680 * day;
  double zx = 0.39785416 * stem / zsinil;
  double zy = zcoshl * ctem + 0.91744867 * zsinhl * stem;
  zx = atan2(zx, zy);
  zx = gam + zx - xnodce;
  double zcosgl = cos(zx), zsingl = sin(zx);

  /* solar terms first, lunar on the second pass */
  double zcosg = zcosgs, zsing = zsings, zcosi = zcosis, zsini = zsinis;
  double zcosh = cnodm, zsinh = snodm;
  double cc = c1ss;
  double xnoi = 1.0 / nm;

  double s1 = 0, s2 = 0, s3 = 0, s4 = 0, s5 = 0, s6 = 0, s7 = 0;
  double z1 = 0, z2 = 0, z3 = 0, z11 = 0, z12 = 0, z13 = 0;
  double z21 = 0, z22 = 0, z23 = 0, z31 = 0, z32 = 0, z33 = 0;
  double ss1 = 0, ss2 = 0, ss3 = 0, ss4 = 0, ss5 = 0, ss6 = 0, ss7 = 0;
  double sz1 = 0, sz2 = 0, sz3 = 0, sz11 = 0, sz12 = 0, sz13 = 0;
  double sz21 = 0, sz22 = 0, sz23 = 0, sz31 = 0, sz32 = 0, sz33 = 0;

  for (int lsflg = 1; lsflg <= 2; lsflg++) {
    double a1 = zcosg * zcosh + zsing * zcosi * zsinh;
    double a3 = -zsing * zcosh + zcosg * zcosi * zsinh;
    double a7 = -zcosg * zsinh + zsing * zcosi * zcosh;
    double a8 = zsing * zsini;
    double a9 = zsing * zsinh + zcosg * zcosi * zcosh;
    double a10 = zcosg * zsini;
    double a2 = cosim * a7 + sinim * a8;
    double a4 = cosim * a9 + sinim * a10;
    double a5 = -sinim * a7 + cosim * a8;
    double a6 = -sinim * a9 + cosim * a10;

    double x1 = a1 * cosomm + a2 * sinomm;
    double x2 = a3 * cosomm + a4 * sinomm;
    double x3 = -a1 * sinomm + a2 * cosomm;
    double x4 = -a3 * sinomm + a4 * cosomm;
    double x5 = a5 * sinomm;
    double x6 = a6 * sinomm;
    double x7 = a5 * cosomm;
    double x8 = a6 * cosomm;

    z31 = 12.0 * x1 * x1 - 3.0 * x3 * x3;
    z32 = 24.0 * x1 * x2 - 6.0 * x3 * x4;
    z33 = 12.0 * x2 * x2 - 3.0 * x4 * x4;
    z1 = 3.0 * (a1 * a1 + a2 * a2) + z31 * emsq;
    z2 = 6.0 * (a1 * a3 + a2 * a4) + z32 * emsq;
    z3 = 3.0 * (a3 * a3 + a4 * a4) + z33 * emsq;
    z11 = -6.0 * a1 * a5 + emsq * (-24.0 * x1 * x7 - 6.0 * x3 * x5);
    z12 = -6.0 * (a1 * a6 + a3 * a5) + emsq *
          (-24.0 * (x2 * x7 + x1 * x8) - 6.0 * (x3 * x6 + x4 * x5));
    z13 = -6.0 * a3 * a6 + emsq * (-24.0 * x2 * x8 - 6.0 * x4 * x6);
    z21 = 6.0 * a2 * a5 + emsq * (24.0 * x1 * x5 - 6.0 * x3 * x7);
    z22 = 6.0 * (a4 * a5 + a2 * a6) + emsq *
          (24.0 * (x2 * x5 + x1 * x6) - 6.0 * (x4 * x7 + x3 * x8));
    z23 = 6.0 * a4 * a6 + emsq * (24.0 * x2 * x6 - 6.0 * x4 * x8);
    z1 = z1 + z1 + betasq * z31;
    z2 = z2 + z2 + betasq * z32;
    z3 = z3 + z3 + betasq * z33;
    s3 = cc * xnoi;
    s2 = -0.5 * s3 / rtemsq;
    s4 = s3 * rtemsq;
    s1 = -15.0 * em * s4;
    s5 = x1 * x3 + x2 * x4;
    s6 = x2 * x3 + x1 * x4;
    s7 = x2 * x4 - x1 * x3;

    if (lsflg == 1) {            /* keep the solar set, switch to the moon */
      ss1 = s1; ss2 = s2; ss3 = s3; ss4 = s4; ss5 = s5; ss6 = s6; ss7 = s7;
      sz1 = z1; sz2 = z2; sz3 = z3;
      sz11 = z11; sz12 = z12; sz13 = z13;
      sz21 = z21; sz22 = z22; sz23 = z23;
      sz31 = z31; sz32 = z32; sz33 = z33;
      zcosg = zcosgl; zsing = zsingl; zcosi = zcosil; zsini = zsinil;
      zcosh = zcoshl * cnodm + zsinhl * snodm;
      zsinh = snodm * zcoshl - cnodm * zsinhl;
      cc = c1l;
    }
  }

  r->zmol = fmod(4.7199672 + 0.22997150 * day - gam, TWOPI);
  r->zmos = fmod(6.2565837 + 0.017201977 * day, TWOPI);

  /* solar periodic coefficients */
  r->se2 = 2.0 * ss1 * ss6;
  r->se3 = 2.0 * ss1 * ss7;
  r->si2 = 2.0 * ss2 * sz12;
  r->si3 = 2.0 * ss2 * (sz13 - sz11);
  r->sl2 = -2.0 * ss3 * sz2;
  r->sl3 = -2.0 * ss3 * (sz3 - sz1);
  r->sl4 = -2.0 * ss3 * (-21.0 - 9.0 * emsq) * ZES;
  r->sgh2 = 2.0 * ss4 * sz32;
  r->sgh3 = 2.0 * ss4 * (sz33 - sz31);
  r->sgh4 = -18.0 * ss4 * ZES;
  r->sh2 = -2.0 * ss2 * sz22;
  r->sh3 = -2.0 * ss2 * (sz23 - sz21);

  /* lunar periodic coefficients */
  r->ee2 = 2.0 * s1 * s6;
  r->e3 = 2.0 * s1 * s7;
  r->xi2 = 2.0 * s2 * z12;
  r->xi3 = 2.0 * s2 * (z13 - z11);
  r->xl2 = -2.0 * s3 * z2;
  r->xl3 = -2.0 * s3 * (z3 - z1);
  r->xl4 = -2.0 * s3 * (-21.0 - 9.0 * emsq) * ZEL;
  r->xgh2 = 2.0 * s4 * z32;
  r->xgh3 = 2.0 * s4 * (z33 - z31);
  r->xgh4 = -18.0 * s4 * ZEL;
  r->xh2 = -2.0 * s2 * z22;
  r->xh3 = -2.0 * s2 * (z23 - z21);

  o->sinim = sinim; o->cosim = cosim; o->em = em; o->emsq = emsq; o->nm = nm;
  o->s1 = s1; o->s2 = s2; o->s3 = s3; o->s4 = s4; o->s5 = s5;
  o->ss1 = ss1; o->ss2 = ss2; o->ss3 = ss3; o->ss4 = ss4; o->ss5 = ss5;
  o->sz1 = sz1; o->sz3 = sz3; o->sz11 = sz11; o->sz13 = sz13;
  o->sz21 = sz21; o->sz23 = sz23; o->sz31 = sz31; o->sz33 = sz33;
  o->z1 = z1; o->z3 = z3; o->z11 = z11; o->z13 = z13;
  o->z21 = z21; o->z23 = z23; o->z31 = z31; o->z33 = z33;
}

/* ---- deep space: dsinit. Lunar-solar secular rates, and the geopotential
 * resonance terms for the two commensurable periods: one day (irez 1) and
 * half a day with e >= 0.5 (irez 2, the Molniya class). Called at the epoch
 * (t = 0), so the reference's in-place update of the mean elements is a
 * no-op here and is left out. ---- */
static void dsinit(const sgp4_dscom *c, double xpidot, sgp4_rec *r) {
  const double q22 = 1.7891679e-6, q31 = 2.1460748e-6, q33 = 2.2123015e-7;
  const double root22 = 1.7891679e-6, root44 = 7.3636953e-9;
  const double root54 = 2.1765803e-9, root32 = 3.7393792e-7;
  const double root52 = 1.1428639e-7;
  const double x2o3 = 2.0 / 3.0;

  double nm = c->nm, em = c->em, emsq = c->emsq;
  double sinim = c->sinim, cosim = c->cosim;
  double inclm = r->inclo;
  double eccsq = r->ecco * r->ecco;

  r->irez = 0;
  if (nm < 0.0052359877 && nm > 0.0034906585) r->irez = 1;
  if (nm >= 8.26e-3 && nm <= 9.24e-3 && em >= 0.5) r->irez = 2;

  /* solar terms */
  double ses = c->ss1 * ZNS * c->ss5;
  double sis = c->ss2 * ZNS * (c->sz11 + c->sz13);
  double sls = -ZNS * c->ss3 * (c->sz1 + c->sz3 - 14.0 - 6.0 * emsq);
  double sghs = c->ss4 * ZNS * (c->sz31 + c->sz33 - 6.0);
  double shs = -ZNS * c->ss2 * (c->sz21 + c->sz23);
  if (inclm < 5.2359877e-2 || inclm > PI - 5.2359877e-2) shs = 0.0;
  if (sinim != 0.0) shs = shs / sinim;
  double sgs = sghs - cosim * shs;

  /* lunar terms */
  r->dedt = ses + c->s1 * ZNL * c->s5;
  r->didt = sis + c->s2 * ZNL * (c->z11 + c->z13);
  r->dmdt = sls - ZNL * c->s3 * (c->z1 + c->z3 - 14.0 - 6.0 * emsq);
  double sghl = c->s4 * ZNL * (c->z31 + c->z33 - 6.0);
  double shll = -ZNL * c->s2 * (c->z21 + c->z23);
  if (inclm < 5.2359877e-2 || inclm > PI - 5.2359877e-2) shll = 0.0;
  r->domdt = sgs + sghl;
  r->dnodt = shs;
  if (sinim != 0.0) {
    r->domdt = r->domdt - cosim / sinim * shll;
    r->dnodt = r->dnodt + shll / sinim;
  }

  if (r->irez == 0) return;

  double theta = fmod(r->gsto, TWOPI);       /* tc = 0 at the epoch */
  double aonv = pow(nm / XKE, x2o3);

  if (r->irez == 2) {            /* geopotential resonance, 12 hour orbits */
    double cosisq = cosim * cosim;
    em = r->ecco;
    emsq = eccsq;
    double eoc = em * emsq;
    double g201 = -0.306 - (em - 0.64) * 0.440;
    double g211, g310, g322, g410, g422, g520, g521, g532, g533;

    if (em <= 0.65) {
      g211 = 3.616 - 13.2470 * em + 16.2900 * emsq;
      g310 = -19.302 + 117.3900 * em - 228.4190 * emsq + 156.5910 * eoc;
      g322 = -18.9068 + 109.7927 * em - 214.6334 * emsq + 146.5816 * eoc;
      g410 = -41.122 + 242.6940 * em - 471.0940 * emsq + 313.9530 * eoc;
      g422 = -146.407 + 841.8800 * em - 1629.014 * emsq + 1083.4350 * eoc;
      g520 = -532.114 + 3017.977 * em - 5740.032 * emsq + 3708.2760 * eoc;
    } else {
      g211 = -72.099 + 331.819 * em - 508.738 * emsq + 266.724 * eoc;
      g310 = -346.844 + 1582.851 * em - 2415.925 * emsq + 1246.113 * eoc;
      g322 = -342.585 + 1554.908 * em - 2366.899 * emsq + 1215.972 * eoc;
      g410 = -1052.797 + 4758.686 * em - 7193.992 * emsq + 3651.957 * eoc;
      g422 = -3581.690 + 16178.110 * em - 24462.770 * emsq + 12422.520 * eoc;
      if (em > 0.715)
        g520 = -5149.66 + 29936.92 * em - 54087.36 * emsq + 31324.56 * eoc;
      else
        g520 = 1464.74 - 4664.75 * em + 3763.64 * emsq;
    }
    if (em < 0.7) {
      g533 = -919.22770 + 4988.6100 * em - 9064.7700 * emsq + 5542.21 * eoc;
      g521 = -822.71072 + 4568.6173 * em - 8491.4146 * emsq + 5337.524 * eoc;
      g532 = -853.66600 + 4690.2500 * em - 8624.7700 * emsq + 5341.4 * eoc;
    } else {
      g533 = -37995.780 + 161616.52 * em - 229838.20 * emsq + 109377.94 * eoc;
      g521 = -51752.104 + 218913.95 * em - 309468.16 * emsq + 146349.42 * eoc;
      g532 = -40023.880 + 170470.89 * em - 242699.48 * emsq + 115605.82 * eoc;
    }

    double sini2 = sinim * sinim;
    double f220 = 0.75 * (1.0 + 2.0 * cosim + cosisq);
    double f221 = 1.5 * sini2;
    double f321 = 1.875 * sinim * (1.0 - 2.0 * cosim - 3.0 * cosisq);
    double f322 = -1.875 * sinim * (1.0 + 2.0 * cosim - 3.0 * cosisq);
    double f441 = 35.0 * sini2 * f220;
    double f442 = 39.3750 * sini2 * sini2;
    double f522 = 9.84375 * sinim * (sini2 * (1.0 - 2.0 * cosim - 5.0 * cosisq) +
                  0.33333333 * (-2.0 + 4.0 * cosim + 6.0 * cosisq));
    double f523 = sinim * (4.92187512 * sini2 * (-2.0 - 4.0 * cosim +
                  10.0 * cosisq) + 6.56250012 * (1.0 + 2.0 * cosim - 3.0 * cosisq));
    double f542 = 29.53125 * sinim * (2.0 - 8.0 * cosim + cosisq *
                  (-12.0 + 8.0 * cosim + 10.0 * cosisq));
    double f543 = 29.53125 * sinim * (-2.0 - 8.0 * cosim + cosisq *
                  (12.0 + 8.0 * cosim - 10.0 * cosisq));
    double xno2 = nm * nm;
    double ainv2 = aonv * aonv;
    double temp1 = 3.0 * xno2 * ainv2;
    double temp = temp1 * root22;
    r->d2201 = temp * f220 * g201;
    r->d2211 = temp * f221 * g211;
    temp1 = temp1 * aonv;
    temp = temp1 * root32;
    r->d3210 = temp * f321 * g310;
    r->d3222 = temp * f322 * g322;
    temp1 = temp1 * aonv;
    temp = 2.0 * temp1 * root44;
    r->d4410 = temp * f441 * g410;
    r->d4422 = temp * f442 * g422;
    temp1 = temp1 * aonv;
    temp = temp1 * root52;
    r->d5220 = temp * f522 * g520;
    r->d5232 = temp * f523 * g532;
    temp = 2.0 * temp1 * root54;
    r->d5421 = temp * f542 * g521;
    r->d5433 = temp * f543 * g533;
    r->xlamo = fmod(r->mo + r->nodeo + r->nodeo - theta - theta, TWOPI);
    r->xfact = r->mdot + r->dmdt + 2.0 * (r->nodedot + r->dnodt - RPTIM) - r->no;
  }

  if (r->irez == 1) {            /* synchronous resonance */
    double g200 = 1.0 + emsq * (-2.5 + 0.8125 * emsq);
    double g310 = 1.0 + 2.0 * emsq;
    double g300 = 1.0 + emsq * (-6.0 + 6.60937 * emsq);
    double f220 = 0.75 * (1.0 + cosim) * (1.0 + cosim);
    double f311 = 0.9375 * sinim * sinim * (1.0 + 3.0 * cosim) - 0.75 * (1.0 + cosim);
    double f330 = 1.0 + cosim;
    f330 = 1.875 * f330 * f330 * f330;
    r->del1 = 3.0 * nm * nm * aonv * aonv;
    r->del2 = 2.0 * r->del1 * f220 * g200 * q22;
    r->del3 = 3.0 * r->del1 * f330 * g300 * q33 * aonv;
    r->del1 = r->del1 * f311 * g310 * q31 * aonv;
    r->xlamo = fmod(r->mo + r->nodeo + r->argpo - theta, TWOPI);
    r->xfact = r->mdot + xpidot - RPTIM + r->dmdt + r->domdt + r->dnodt - r->no;
  }
}

/* ---- deep space: dspace. Lunar-solar secular drift of the mean elements at
 * t, and for a resonant orbit the numerical integration of the resonance in
 * 720-minute steps. The integrator starts from the epoch on every call (the
 * reference's restart condition, taken always) so the record stays const. ---- */
static void dspace(const sgp4_rec *r, double t, double *em, double *argpm,
                   double *inclm, double *mm, double *nodem, double *nm) {
  const double fasx2 = 0.13130908, fasx4 = 2.8843198, fasx6 = 0.37448087;
  const double g22 = 5.7686396, g32 = 0.95240898, g44 = 1.8014998;
  const double g52 = 1.0508330, g54 = 4.4108898;
  const double stepp = 720.0, stepn = -720.0, step2 = 259200.0;

  double theta = fmod(r->gsto + t * RPTIM, TWOPI);
  *em = *em + r->dedt * t;
  *inclm = *inclm + r->didt * t;
  *argpm = *argpm + r->domdt * t;
  *nodem = *nodem + r->dnodt * t;
  *mm = *mm + r->dmdt * t;

  if (r->irez == 0) return;

  double atime = 0.0, xni = r->no, xli = r->xlamo;
  double delt = t > 0.0 ? stepp : stepn;
  double xndt = 0.0, xldot = 0.0, xnddt = 0.0, ft = 0.0;

  for (;;) {
    if (r->irez != 2) {          /* near-synchronous */
      xndt = r->del1 * sin(xli - fasx2) + r->del2 * sin(2.0 * (xli - fasx4)) +
             r->del3 * sin(3.0 * (xli - fasx6));
      xldot = xni + r->xfact;
      xnddt = r->del1 * cos(xli - fasx2) +
              2.0 * r->del2 * cos(2.0 * (xli - fasx4)) +
              3.0 * r->del3 * cos(3.0 * (xli - fasx6));
      xnddt = xnddt * xldot;
    } else {                     /* near half-day */
      double xomi = r->argpo + r->argpdot * atime;
      double x2omi = xomi + xomi;
      double x2li = xli + xli;
      xndt = r->d2201 * sin(x2omi + xli - g22) + r->d2211 * sin(xli - g22) +
             r->d3210 * sin(xomi + xli - g32) + r->d3222 * sin(-xomi + xli - g32) +
             r->d4410 * sin(x2omi + x2li - g44) + r->d4422 * sin(x2li - g44) +
             r->d5220 * sin(xomi + xli - g52) + r->d5232 * sin(-xomi + xli - g52) +
             r->d5421 * sin(xomi + x2li - g54) + r->d5433 * sin(-xomi + x2li - g54);
      xldot = xni + r->xfact;
      xnddt = r->d2201 * cos(x2omi + xli - g22) + r->d2211 * cos(xli - g22) +
              r->d3210 * cos(xomi + xli - g32) + r->d3222 * cos(-xomi + xli - g32) +
              r->d5220 * cos(xomi + xli - g52) + r->d5232 * cos(-xomi + xli - g52) +
              2.0 * (r->d4410 * cos(x2omi + x2li - g44) +
                     r->d4422 * cos(x2li - g44) + r->d5421 * cos(xomi + x2li - g54) +
                     r->d5433 * cos(-xomi + x2li - g54));
      xnddt = xnddt * xldot;
    }

    if (fabs(t - atime) < stepp) { ft = t - atime; break; }
    xli = xli + xldot * delt + xndt * step2;
    xni = xni + xndt * delt + xnddt * step2;
    atime = atime + delt;
  }

  *nm = xni + xndt * ft + xnddt * ft * ft * 0.5;
  double xl = xli + xldot * ft + xndt * ft * ft * 0.5;
  if (r->irez != 1) *mm = xl - 2.0 * *nodem + 2.0 * theta;
  else              *mm = xl - *nodem - *argpm + theta;
  /* the reference's nm = no + (nm - no) */
  double dndt = *nm - r->no;
  *nm = r->no + dndt;
}

/* ---- deep space: dpper. Lunar-solar long-period periodics applied to the
 * osculating-bound elements at t. Low inclinations take the Lyddane form
 * (the reference's choice: the PERTURBED inclination against 0.2 rad). ---- */
static void dpper(const sgp4_rec *r, double t, double *ep, double *inclp,
                  double *nodep, double *argpp, double *mp) {
  double zm = r->zmos + ZNS * t;
  double zf = zm + 2.0 * ZES * sin(zm);
  double sinzf = sin(zf);
  double f2 = 0.5 * sinzf * sinzf - 0.25;
  double f3 = -0.5 * sinzf * cos(zf);
  double ses = r->se2 * f2 + r->se3 * f3;
  double sis = r->si2 * f2 + r->si3 * f3;
  double sls = r->sl2 * f2 + r->sl3 * f3 + r->sl4 * sinzf;
  double sghs = r->sgh2 * f2 + r->sgh3 * f3 + r->sgh4 * sinzf;
  double shs = r->sh2 * f2 + r->sh3 * f3;
  zm = r->zmol + ZNL * t;
  zf = zm + 2.0 * ZEL * sin(zm);
  sinzf = sin(zf);
  f2 = 0.5 * sinzf * sinzf - 0.25;
  f3 = -0.5 * sinzf * cos(zf);
  double sel = r->ee2 * f2 + r->e3 * f3;
  double sil = r->xi2 * f2 + r->xi3 * f3;
  double sll = r->xl2 * f2 + r->xl3 * f3 + r->xl4 * sinzf;
  double sghl = r->xgh2 * f2 + r->xgh3 * f3 + r->xgh4 * sinzf;
  double shll = r->xh2 * f2 + r->xh3 * f3;
  double pe = ses + sel;
  double pinc = sis + sil;
  double pl = sls + sll;
  double pgh = sghs + sghl;
  double ph = shs + shll;

  *inclp = *inclp + pinc;
  *ep = *ep + pe;
  double sinip = sin(*inclp), cosip = cos(*inclp);

  if (*inclp >= 0.2) {
    ph = ph / sinip;
    pgh = pgh - cosip * ph;
    *argpp = *argpp + pgh;
    *nodep = *nodep + ph;
    *mp = *mp + pl;
  } else {                       /* Lyddane modification */
    double sinop = sin(*nodep), cosop = cos(*nodep);
    double alfdp = sinip * sinop;
    double betdp = sinip * cosop;
    double dalf = ph * cosop + pinc * cosip * sinop;
    double dbet = -ph * sinop + pinc * cosip * cosop;
    alfdp = alfdp + dalf;
    betdp = betdp + dbet;
    *nodep = fmod(*nodep, TWOPI);
    if (*nodep < 0.0 && SGP4_AFSPC) *nodep = *nodep + TWOPI;
    double xls = *mp + *argpp + cosip * *nodep;
    double dls = pl + pgh - pinc * *nodep * sinip;
    xls = xls + dls;
    double xnoh = *nodep;
    *nodep = atan2(alfdp, betdp);
    if (*nodep < 0.0 && SGP4_AFSPC) *nodep = *nodep + TWOPI;
    if (fabs(xnoh - *nodep) > PI) {
      if (*nodep < xnoh) *nodep = *nodep + TWOPI;
      else               *nodep = *nodep - TWOPI;
    }
    *mp = *mp + pl;
    *argpp = xls - *mp - cosip * *nodep;
  }
}

int sgp4_twoline(const char *l1, const char *l2, sgp4_rec *r) {
  if (!l1 || !l2 || strlen(l1) < 64 || strlen(l2) < 63) return -1;
  memset(r, 0, sizeof *r);

  int epochyr = (int)tlefield(l1, 19, 20);
  double epochdays = tlefield(l1, 21, 32);

  /* bstar: mantissa cols 54-59 with implied leading '.', exp col 60-61 */
  char mant[8]; int mi = 0;
  for (int i = 53; i < 59; i++) mant[mi++] = l1[i];
  mant[mi] = 0;
  int bexp = atoi(l1 + 59);
  double bstar = atof(mant) * 1e-5 * pow(10.0, bexp);

  double inclo = tlefield(l2, 9, 16) * DEG2RAD;
  double nodeo = tlefield(l2, 18, 25) * DEG2RAD;
  char ecc[12]; ecc[0] = '.';
  for (int i = 0; i < 7; i++) ecc[1 + i] = l2[26 + i];
  ecc[8] = 0;
  double ecco = atof(ecc);
  double argpo = tlefield(l2, 35, 42) * DEG2RAD;
  double mo    = tlefield(l2, 44, 51) * DEG2RAD;
  double no    = tlefield(l2, 53, 63) * TWOPI / 1440.0;   /* rad/min */

  int year = epochyr < 57 ? epochyr + 2000 : epochyr + 1900;
  r->jdsatepoch = sgp4_jday_epoch(year, epochdays);
  r->ecco = ecco; r->inclo = inclo; r->nodeo = nodeo;
  r->argpo = argpo; r->mo = mo; r->bstar = bstar;

  /* A mean motion of zero (or a field that did not parse as a number) has no
   * orbit: XKE/no below is a division by it. The reference reports this from
   * the propagator as error 2; refuse it here, before any arithmetic. */
  if (!(no > 0.0)) { r->error = SGP4_ERR_MEAN_MOTION; return -1; }

  /* ---- sgp4init (Vallado 2006) ---- */
  double ss = 78.0 / RE + 1.0;
  double qzms2t = pow((120.0 - 78.0) / RE, 4.0);
  double cosio = cos(inclo), sinio = sin(inclo);
  double cosio2 = cosio * cosio;
  double eccsq = ecco * ecco;
  double omeosq = 1.0 - eccsq;
  double rteosq = sqrt(omeosq);

  /* un-Kozai the mean motion */
  double ak = pow(XKE / no, 2.0 / 3.0);
  double d1 = 0.75 * J2 * (3.0 * cosio2 - 1.0) / (rteosq * omeosq);
  double del = d1 / (ak * ak);
  double adel = ak * (1.0 - del * del - del *
                (1.0 / 3.0 + 134.0 * del * del / 81.0));
  del = d1 / (adel * adel);
  no = no / (1.0 + del);

  double ao = pow(XKE / no, 2.0 / 3.0);
  double po = ao * omeosq;
  double con42 = 1.0 - 5.0 * cosio2;
  r->con41 = -con42 - cosio2 - cosio2;
  double posq = po * po;
  double rp = ao * (1.0 - ecco);
  r->no = no; r->a = ao;

  /* Sidereal time at the epoch. Only the deep-space branch reads it. */
#if SGP4_AFSPC
  {
    double ts70 = (r->jdsatepoch - 2433281.5) - 7305.0;
    double ds70 = floor(ts70 + 1.0e-8);
    double tfrac = ts70 - ds70;
    const double c1 = 1.72027916940703639e-2;
    const double thgr70 = 1.7321343856509374;
    const double fk5r = 5.07551419432269442e-15;
    double c1p2p = c1 + TWOPI;
    r->gsto = fmod(thgr70 + c1 * ds70 + c1p2p * tfrac + ts70 * ts70 * fk5r, TWOPI);
    if (r->gsto < 0.0) r->gsto += TWOPI;
  }
#else
  r->gsto = sgp4_gstime(r->jdsatepoch);
#endif

  /* An epoch perigee below the surface used to be refused here (error 5). The
   * reference dropped that check as unnecessary: the radius test in the
   * propagator (SGP4_ERR_DECAYED) already catches a decayed object, and some
   * element sets that start sub-orbital by this estimate do propagate. */

  double sfour = ss, qzms24 = qzms2t;
  double perige = (rp - 1.0) * RE;
  if (perige < 156.0) {
    sfour = perige - 78.0;
    if (perige < 98.0) sfour = 20.0;
    qzms24 = pow((120.0 - sfour) / RE, 4.0);
    sfour = sfour / RE + 1.0;
  }
  double pinvsq = 1.0 / posq;
  double tsi = 1.0 / (ao - sfour);
  r->eta = ao * ecco * tsi;
  double etasq = r->eta * r->eta;
  double eeta = ecco * r->eta;
  double psisq = fabs(1.0 - etasq);
  double coef = qzms24 * pow(tsi, 4.0);
  double coef1 = coef / pow(psisq, 3.5);
  double cc2 = coef1 * no * (ao * (1.0 + 1.5 * etasq + eeta * (4.0 + etasq)) +
              0.375 * J2 * tsi / psisq * r->con41 *
              (8.0 + 3.0 * etasq * (8.0 + etasq)));
  r->cc1 = bstar * cc2;
  double cc3 = 0.0;
  if (ecco > 1.0e-4)
    cc3 = -2.0 * coef * tsi * J3OJ2 * no * sinio / ecco;
  r->x1mth2 = 1.0 - cosio2;
  r->cc4 = 2.0 * no * coef1 * ao * omeosq *
           (r->eta * (2.0 + 0.5 * etasq) + ecco * (0.5 + 2.0 * etasq) -
            J2 * tsi / (ao * psisq) *
            (-3.0 * r->con41 * (1.0 - 2.0 * eeta + etasq * (1.5 - 0.5 * eeta)) +
             0.75 * r->x1mth2 * (2.0 * etasq - eeta * (1.0 + etasq)) *
             cos(2.0 * argpo)));
  r->cc5 = 2.0 * coef1 * ao * omeosq *
           (1.0 + 2.75 * (etasq + eeta) + eeta * etasq);
  double cosio4 = cosio2 * cosio2;
  double temp1 = 1.5 * J2 * pinvsq * no;
  double temp2 = 0.5 * temp1 * J2 * pinvsq;
  double temp3 = -0.46875 * J4 * pinvsq * pinvsq * no;
  r->mdot = no + 0.5 * temp1 * rteosq * r->con41 +
            0.0625 * temp2 * rteosq * (13.0 - 78.0 * cosio2 + 137.0 * cosio4);
  r->argpdot = -0.5 * temp1 * con42 +
               0.0625 * temp2 * (7.0 - 114.0 * cosio2 + 395.0 * cosio4) +
               temp3 * (3.0 - 36.0 * cosio2 + 49.0 * cosio4);
  double xhdot1 = -temp1 * cosio;
  r->nodedot = xhdot1 + (0.5 * temp2 * (4.0 - 19.0 * cosio2) +
               2.0 * temp3 * (3.0 - 7.0 * cosio2)) * cosio;
  double xpidot = r->argpdot + r->nodedot;
  r->omgcof = bstar * cc3 * cos(argpo);
  r->xmcof = 0.0;
  if (ecco > 1.0e-4) r->xmcof = -(2.0 / 3.0) * coef * bstar / eeta;
  r->nodecf = 3.5 * omeosq * xhdot1 * r->cc1;
  r->t2cof = 1.5 * r->cc1;
  r->xlcof = -0.25 * J3OJ2 * sinio * (3.0 + 5.0 * cosio) /
             ((fabs(1.0 + cosio) > 1.5e-12) ? (1.0 + cosio) : 1.5e-12);
  r->aycof = -0.5 * J3OJ2 * sinio;
  double delmotemp = 1.0 + r->eta * cos(mo);
  r->delmo = delmotemp * delmotemp * delmotemp;
  r->sinmao = sin(mo);
  r->x7thm1 = 7.0 * cosio2 - 1.0;

  r->isimp = 0;
  if (rp < 220.0 / RE + 1.0) r->isimp = 1;

  /* ---- deep space (period >= 225 min): SDP4 ---- */
  if (TWOPI / no >= 225.0) {
    r->deep = 1;
    r->isimp = 1;
    sgp4_dscom c;
    dscom(r->jdsatepoch - 2433281.5, ecco, argpo, 0.0, inclo, nodeo, no, r, &c);
    dsinit(&c, xpidot, r);
  }

  if (!r->isimp) {
    double cc1sq = r->cc1 * r->cc1;
    r->d2 = 4.0 * ao * tsi * cc1sq;
    double temp = r->d2 * tsi * r->cc1 / 3.0;
    r->d3 = (17.0 * ao + sfour) * temp;
    r->d4 = 0.5 * temp * ao * tsi * (221.0 * ao + 31.0 * sfour) * r->cc1;
    r->t3cof = r->d2 + 2.0 * cc1sq;
    r->t4cof = 0.25 * (3.0 * r->d3 + r->cc1 * (12.0 * r->d2 + 10.0 * cc1sq));
    r->t5cof = 0.2 * (3.0 * r->d4 + 12.0 * r->cc1 * r->d3 +
               6.0 * r->d2 * r->d2 + 15.0 * cc1sq * (2.0 * r->d2 + cc1sq));
  }
  return 0;
}

int sgp4_propagate(const sgp4_rec *r, double tsince, double pos[3],
                    double vel[3]) {
  if (r->error || !(r->no > 0.0)) return SGP4_ERR_RECORD;

  double xmdf = r->mo + r->mdot * tsince;
  double argpdf = r->argpo + r->argpdot * tsince;
  double nodedf = r->nodeo + r->nodedot * tsince;
  double argpm = argpdf, mm = xmdf;
  double t2 = tsince * tsince;
  double nodem = nodedf + r->nodecf * t2;
  double tempa = 1.0 - r->cc1 * tsince;
  double tempe = r->bstar * r->cc4 * tsince;
  double templ = r->t2cof * t2;

  if (!r->isimp) {
    double delomg = r->omgcof * tsince;
    double delmtemp = 1.0 + r->eta * cos(xmdf);
    double delm = r->xmcof * (delmtemp * delmtemp * delmtemp - r->delmo);
    double temp = delomg + delm;
    mm = xmdf + temp;
    argpm = argpdf - temp;
    double t3 = t2 * tsince, t4 = t3 * tsince;
    tempa = tempa - r->d2 * t2 - r->d3 * t3 - r->d4 * t4;
    tempe = tempe + r->bstar * r->cc5 * (sin(mm) - r->sinmao);
    templ = templ + r->t3cof * t3 + t4 * (r->t4cof + tsince * r->t5cof);
  }

  double nm = r->no;
  double em = r->ecco;
  double inclm = r->inclo;
  if (r->deep) dspace(r, tsince, &em, &argpm, &inclm, &mm, &nodem, &nm);
  if (!(nm > 0.0)) return SGP4_ERR_MEAN_MOTION;

  double am = pow((XKE / nm), 2.0 / 3.0) * tempa * tempa;
  nm = XKE / pow(am, 1.5);
  em = em - tempe;
  if (em >= 1.0 || em < -0.001) return SGP4_ERR_MEAN_ELTS;
  if (em < 1.0e-6) em = 1.0e-6;
  mm = mm + r->no * templ;
  double xlm = mm + argpm + nodem;
  nodem = fmod(nodem, TWOPI);
  argpm = fmod(argpm, TWOPI);
  xlm = fmod(xlm, TWOPI);
  mm = fmod(xlm - argpm - nodem, TWOPI);

  double sinim = sin(inclm), cosim = cos(inclm);
  double ep = em, xincp = inclm, argpp = argpm, nodep = nodem, mp = mm;
  double sinip = sinim, cosip = cosim;
  double aycof = r->aycof, xlcof = r->xlcof;
  double con41 = r->con41, x1mth2 = r->x1mth2, x7thm1 = r->x7thm1;

  if (r->deep) {
    /* lunar-solar periodics, then the long-period coefficients redone for the
     * perturbed inclination */
    dpper(r, tsince, &ep, &xincp, &nodep, &argpp, &mp);
    if (xincp < 0.0) {
      xincp = -xincp;
      nodep = nodep + PI;
      argpp = argpp - PI;
    }
    if (ep < 0.0 || ep > 1.0) return SGP4_ERR_PERT_ELTS;
    sinip = sin(xincp); cosip = cos(xincp);
    aycof = -0.5 * J3OJ2 * sinip;
    xlcof = -0.25 * J3OJ2 * sinip * (3.0 + 5.0 * cosip) /
            ((fabs(cosip + 1.0) > 1.5e-12) ? (1.0 + cosip) : 1.5e-12);
  }

  /* long-period periodics */
  double axnl = ep * cos(argpp);
  double temp = 1.0 / (am * (1.0 - ep * ep));
  double aynl = ep * sin(argpp) + temp * aycof;
  double xl = mp + argpp + nodep + temp * xlcof * axnl;

  /* solve Kepler */
  double u = fmod(xl - nodep, TWOPI);
  double eo1 = u, tem5 = 9999.9; int ktr = 1;
  double sineo1 = 0, coseo1 = 0;
  while (fabs(tem5) >= 1.0e-12 && ktr <= 10) {
    sineo1 = sin(eo1); coseo1 = cos(eo1);
    tem5 = 1.0 - coseo1 * axnl - sineo1 * aynl;
    tem5 = (u - aynl * coseo1 + axnl * sineo1 - eo1) / tem5;
    if (fabs(tem5) >= 0.95) tem5 = tem5 > 0.0 ? 0.95 : -0.95;
    eo1 = eo1 + tem5; ktr++;
  }

  double ecose = axnl * coseo1 + aynl * sineo1;
  double esine = axnl * sineo1 - aynl * coseo1;
  double el2 = axnl * axnl + aynl * aynl;
  double pl = am * (1.0 - el2);
  if (pl < 0.0) return SGP4_ERR_SEMILATUS;

  double rl = am * (1.0 - ecose);
  double rdotl = sqrt(am) * esine / rl;
  double rvdotl = sqrt(pl) / rl;
  double betal = sqrt(1.0 - el2);
  temp = esine / (1.0 + betal);
  double sinu = am / rl * (sineo1 - aynl - axnl * temp);
  double cosu = am / rl * (coseo1 - axnl + aynl * temp);
  double su = atan2(sinu, cosu);
  double sin2u = (cosu + cosu) * sinu;
  double cos2u = 1.0 - 2.0 * sinu * sinu;
  temp = 1.0 / pl;
  double temp1 = 0.5 * J2 * temp;
  double temp2 = temp1 * temp;

  if (r->deep) {                 /* short-period terms for the perturbed inclination */
    double cosisq = cosip * cosip;
    con41 = 3.0 * cosisq - 1.0;
    x1mth2 = 1.0 - cosisq;
    x7thm1 = 7.0 * cosisq - 1.0;
  }

  double mrt = rl * (1.0 - 1.5 * temp2 * betal * con41) +
               0.5 * temp1 * x1mth2 * cos2u;
  su = su - 0.25 * temp2 * x7thm1 * sin2u;
  double xnode = nodep + 1.5 * temp2 * cosip * sin2u;
  double xinc = xincp + 1.5 * temp2 * cosip * sinip * cos2u;
  double mvt = rdotl - nm * temp1 * x1mth2 * sin2u / XKE;
  double rvdot = rvdotl + nm * temp1 *
                 (x1mth2 * cos2u + 1.5 * con41) / XKE;

  double sinsu = sin(su), cossu = cos(su);
  double snod = sin(xnode), cnod = cos(xnode);
  double sini = sin(xinc), cosi = cos(xinc);
  double xmx = -snod * cosi, xmy = cnod * cosi;
  double ux = xmx * sinsu + cnod * cossu;
  double uy = xmy * sinsu + snod * cossu;
  double uz = sini * sinsu;
  double vx = xmx * cossu - cnod * sinsu;
  double vy = xmy * cossu - snod * sinsu;
  double vz = sini * cossu;

  pos[0] = mrt * ux * RE;
  pos[1] = mrt * uy * RE;
  pos[2] = mrt * uz * RE;
  double vkmps = RE * XKE / 60.0;
  vel[0] = (mvt * ux + rvdot * vx) * vkmps;
  vel[1] = (mvt * uy + rvdot * vy) * vkmps;
  vel[2] = (mvt * uz + rvdot * vz) * vkmps;
  if (mrt < 1.0) return SGP4_ERR_DECAYED;
  /* A comparison with NaN is false, so every test above lets one through. A
   * position that is not a number is not a position. */
  if (!isfinite(pos[0]) || !isfinite(pos[1]) || !isfinite(pos[2]) ||
      !isfinite(vel[0]) || !isfinite(vel[1]) || !isfinite(vel[2]))
    return SGP4_ERR_NONFINITE;
  return SGP4_OK;
}

void sgp4_geodetic(const double pos[3], double gmst,
                   double *lon_deg, double *lat_deg, double *alt_km) {
  /* satellite.js eciToGeodetic (WGS-84 ellipsoid). */
  const double a = 6378.137;
  const double e2 = 6.69437999014e-3;
  double r = sqrt(pos[0] * pos[0] + pos[1] * pos[1]);
  double lon = atan2(pos[1], pos[0]) - gmst;
  while (lon < -PI) lon += TWOPI;
  while (lon > PI) lon -= TWOPI;
  double lat = atan2(pos[2], r);
  double C = 1.0;
  for (int i = 0; i < 20; i++) {
    C = 1.0 / sqrt(1.0 - e2 * sin(lat) * sin(lat));
    lat = atan2(pos[2] + a * C * e2 * sin(lat), r);
  }
  /* r/cos(lat) - aC is 0/0 over a pole (it returned -6399 km there). Poleward
   * of 45 degrees use the equivalent z/sin(lat) - aC(1-e2), which is exact on
   * the ellipsoid and well conditioned where sin(lat) is large. */
  double alt = (fabs(lat) > PI / 4)
             ? pos[2] / sin(lat) - a * C * (1.0 - e2)
             : r / cos(lat) - a * C;
  *lon_deg = lon / DEG2RAD;
  *lat_deg = lat / DEG2RAD;
  *alt_km = alt;
}
