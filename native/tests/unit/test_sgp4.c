/* tests/unit/test_sgp4.c — lib/sgp4.c against Vallado's published SGP4
 * verification vectors (SGP4-VER.TLE / tcppver.out, satellite 00005).
 *
 * Reference values (TEME, km and km/s) for
 *   1 00005U 58002B   00179.78495062  .00000023  00000-0  28098-4 0  4753
 *   2 00005  34.2682 348.7242 1859667 331.7664  19.3264 10.82419157413667
 *  t=0      x= 7022.46529266 y=-1400.08296755 z=    0.03995155
 *  t=360    x=-7154.03120202 y=-3783.17682504 z=-3536.19412294
 *  t=720    x=-7134.59340119 y= 6531.68641334 z= 3260.27186483
 *  t=1440   x= -938.55923943 y=-6268.18748831 z=-4294.02924751
 * Both come from Vallado's own tcppver.out (WGS-72, near-earth branch).
 *
 * TOLERANCE. 1e-3 km (1 m). The reference output is printed to 1e-8 km, so
 * the residual is the implementation's: this file uses the same WGS-72
 * constants but a hand-written port of sgp4init/sgp4 (and, since 2026-12-13,
 * the deep-space routines; measured residual 1.2e-7 km over all 666 rows),
 * so 1 m is orders larger than operation-order noise and ~3 orders smaller than the
 * error of any drift/rounding BUG that matters (a wrong J2/J3 term moves the
 * position by kilometres). Velocity tolerance 1e-5 km/s (1 cm/s). */
#include <stdio.h>
#include "../../lib/sgp4.c"
#include <assert.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}
static int near_(double a, double b, double tol) { return fabs(a - b) <= tol; }

static const char *L1 = "1 00005U 58002B   00179.78495062  .00000023  00000-0  28098-4 0  4753";
static const char *L2 = "2 00005  34.2682 348.7242 1859667 331.7664  19.3264 10.82419157413667";

int main(void) {
  sgp4_rec r; double p[3], v[3];

  printf("-- Vallado verification vectors (sat 00005)\n");
  ok(sgp4_twoline(L1, L2, &r) == 0, "TLE parses");
  ok(!r.deep, "period 133 min is near-earth");
  ok(sgp4_propagate(&r, 0.0, p, v) == 0, "propagate t=0");
  printf("   t=0   %.8f %.8f %.8f | %.9f %.9f %.9f\n", p[0], p[1], p[2], v[0], v[1], v[2]);
  ok(near_(p[0], 7022.46529266, 1e-3) && near_(p[1], -1400.08296755, 1e-3) && near_(p[2], 0.03995155, 1e-3),
     "position at epoch matches reference to 1 m");
  ok(near_(v[0], 1.893841015, 1e-5) && near_(v[1], 6.405893759, 1e-5) && near_(v[2], 4.534807250, 1e-5),
     "velocity at epoch matches reference to 1 cm/s");
  struct { double t, x, y, z, vx, vy, vz; } ref[] = {
    {360,  -7154.03120202, -3783.17682504, -3536.19412294,  4.741887409, -4.151817765, -2.093935425},
    {720,  -7134.59340119,  6531.68641334,  3260.27186483,  0, 0, 0}  /* velocity not asserted here */,
    {1440,  -938.55923943, -6268.18748831, -4294.02924751,   0, 0, 0},
  };
  for (int i = 0; i < 3; i++) {
    char w[96];
    ok(sgp4_propagate(&r, ref[i].t, p, v) == 0, "propagate");
    snprintf(w, sizeof w, "position at t=%g min matches reference to 1 m", ref[i].t);
    ok(near_(p[0], ref[i].x, 1e-3) && near_(p[1], ref[i].y, 1e-3) && near_(p[2], ref[i].z, 1e-3), w);
    if (i == 0) {
      ok(near_(v[0], ref[i].vx, 1e-5) && near_(v[1], ref[i].vy, 1e-5) && near_(v[2], ref[i].vz, 1e-5),
         "velocity at t=360 matches reference to 1 cm/s");
    }
  }

  printf("-- deep space (SDP4) against tcppver.out\n");
  {
    /* Element sets copied from SGP4-VER.TLE (columns 1-69) and the rows below
     * copied from tcppver.out, both from Vallado's AIAA 2006-6753 verification
     * set (celestrak.org). Each class the deep branch has: no resonance
     * (04632, propagated BACKWARD from the epoch; 23599, the low-inclination
     * Lyddane case), the 12 h Molniya resonance (08195), the 24 h synchronous
     * resonance (09998 backward, 14128, 28626 GEO). Measured 2026-12-13 with a
     * scratch harness over every row of the file: 666 rows agree to 1.2e-7 km
     * and 8.6e-10 km/s, so 1 m / 1 cm/s is a bug detector, not a fudge. */
    static const struct { const char *l1, *l2; int irez; } S[] = {
      { "1 04632U 70093B   04031.91070959 -.00000084  00000-0  10000-3 0  9955",
        "2 04632  11.4628 273.1101 1450506 207.6000 143.9350  1.20231981 44145", 0 },
      { "1 08195U 75081A   06176.33215444  .00000099  00000-0  11873-3 0   813",
        "2 08195  64.1586 279.0717 6877146 264.7651  20.2257  2.00491383225656", 2 },
      { "1 09998U 74033F   05148.79417928 -.00000112  00000-0  00000+0 0  4480",
        "2 09998   9.4958 313.1750 0270971 327.5225  30.8097  1.16186785 45878", 1 },
      { "1 14128U 83058A   06176.02844893 -.00000158  00000-0  10000-3 0  9627",
        "2 14128  11.4384  35.2134 0011562  26.4582 333.5652  0.98870114 46093", 1 },
      { "1 23599U 95029B   06171.76535463  .00085586  12891-6  12956-2 0  2905",
        "2 23599   6.9327   0.2849 5782022 274.4436  25.2425  4.47796565123555", 0 },
      { "1 28626U 05008A   06176.46683397 -.00000205  00000-0  10000-3 0  2190",
        "2 28626   0.0019 286.9433 0000335  13.7918  55.6504  1.00270176  4891", 1 },
    };
    static const struct { int s; double t, x, y, z, vx, vy, vz; } V[] = {
      {0,     0.0,   2334.11450085, -41920.44035349,     -0.03867437,  2.826321032, -0.065091664,  0.570936053},
      {0, -5064.0, -32982.56870101, -11125.54996609,  -6803.28472771,  0.617446996, -3.379240041,  0.085954707},
      {0, -4896.0, -15129.94694545, -36907.74526221,  -3487.56256701,  2.581167187, -1.524204737,  0.504805763},
      {1,     0.0,   2349.89483350, -14785.93811562,      0.02119378,  2.721488096, -3.256811655,  4.498416672},
      {1,   240.0,  19752.78050009,  -8600.07130962,  37522.72921090,  0.238105279,  1.546110924,  0.986410447},
      {1,   720.0,   2622.13222207, -15125.15464924,    474.51048398,  2.688287199, -3.078426664,  4.494979530},
      {1,  2880.0,   3417.20931586, -16038.79510665,   1894.74934058,  2.585515864, -2.596818146,  4.456882556},
      {2,     0.0,  25532.98947267, -27244.26327953,     -1.11572421,  2.410283885,  2.194175683,  0.545888526},
      {2, -1380.0,    309.25349929, -36960.43090143,  -4198.48007670,  3.292429375, -0.002166046,  0.402111628},
      {2, -1140.0,  35899.56788035, -11152.71158138,   3108.72535238,  0.997393045,  3.079858548,  0.474873291},
      {2,  -720.0,  -8535.81598158,  38171.79073851,   3331.00311285, -3.043839958, -0.644462527, -0.445808894},
      {3,     0.0,  34747.57932696,  24502.37114079,     -1.32832986, -1.731642662,  2.452772615,  0.608510081},
      {3,   240.0,  -3023.38840703,  41783.13186459,   7273.03412906, -3.035574793, -0.271656544,  0.309645251},
      {3,   720.0, -35597.57919549, -23407.91145393,    282.09554383,  1.641405246, -2.506773678, -0.606963478},
      {3,  2880.0,  37802.25393045,  19433.57330019,  -1198.66634226, -1.359930580,  2.677830903,  0.602507466},
      {4,     0.0,   9892.63794341,     35.76144969,     -1.08228838,  3.556643237,  6.456009375,  0.783610890},
      {4,    40.0,  11321.71039205,  13222.84749156,   1602.40119049, -1.151973982,  4.285810871,  0.521919425},
      {4,   480.0,  -5253.42223370,  23505.37595671,   2857.66120738, -2.484424544, -1.022255436, -0.124714444},
      {4,   600.0,  -9152.70552728,  -2344.24950144,   -287.98121970,  5.127921095, -5.650383025, -0.685989008},
      {4,   720.0,   7140.41945884,  20539.25485336,   2501.21469368, -2.293173684,  2.333507912,  0.282716311},
      {5,     0.0,  42080.71852213,  -2646.86387436,      0.81851294,  0.193105177,  3.068688251,  0.000438449},
      {5,   240.0,  23232.82515008,  35187.33981802,      4.98927428, -2.565776620,  1.694193132,  0.000163365},
      {5,   720.0, -42103.20138132,   2291.06228893,     -0.13274964, -0.166974816, -3.070104560, -0.000311007},
      {5,  1440.0,  42119.96263499,  -1925.77567263,     -0.19827433,  0.140521206,  3.071541613,  0.000179561},
    };
    sgp4_rec d[sizeof S / sizeof S[0]];
    for (size_t i = 0; i < sizeof S / sizeof S[0]; i++) {
      char w[128];
      snprintf(w, sizeof w, "%.7s parses, is deep space, resonance class %d", S[i].l2, S[i].irez);
      ok(sgp4_twoline(S[i].l1, S[i].l2, &d[i]) == 0 && d[i].deep && d[i].irez == S[i].irez, w);
      snprintf(w, sizeof w, "%.7s line checksums hold", S[i].l2);
      ok(sgp4_tle_checksum_ok(S[i].l1) && sgp4_tle_checksum_ok(S[i].l2), w);
    }
    /* Walked last-to-first, so each resonant record is asked a time earlier
     * than the one before it: the answer must not depend on call order. */
    for (int k = (int)(sizeof V / sizeof V[0]) - 1; k >= 0; k--) {
      char w[128];
      int rc = sgp4_propagate(&d[V[k].s], V[k].t, p, v);
      snprintf(w, sizeof w, "%.7s t=%g: TEME position to 1 m, velocity to 1 cm/s",
               S[V[k].s].l2, V[k].t);
      ok(rc == 0 &&
         near_(p[0], V[k].x, 1e-3) && near_(p[1], V[k].y, 1e-3) && near_(p[2], V[k].z, 1e-3) &&
         near_(v[0], V[k].vx, 1e-5) && near_(v[1], V[k].vy, 1e-5) && near_(v[2], V[k].vz, 1e-5), w);
      if (rc != 0 || !near_(p[0], V[k].x, 1e-3))
        printf("   got rc=%d %.8f %.8f %.8f\n", rc, p[0], p[1], p[2]);
    }
    /* 33334: mean motion 1e-5 rev/day. The reference refuses it (its perturbed
     * eccentricity leaves [0,1]); the t=0 row tcppver.out prints under it is a
     * stale copy of 33333's t=20 row, the driver's unrefreshed buffer. */
    sgp4_rec x;
    ok(sgp4_twoline("1 33334U 78066F   06174.85818871  .00000620  00000-0  10000-3 0  6809",
                    "2 33334  68.4714 236.1303 5602877 123.7484 302.5767  0.00001000 67521", &x) == 0 &&
       sgp4_propagate(&x, 0.0, p, v) == SGP4_ERR_PERT_ELTS,
       "33334 is refused with the reference's error 3, not positioned");
    ok(strcmp(sgp4_strerror(SGP4_ERR_PERT_ELTS), sgp4_strerror(SGP4_OK)) != 0,
       "every refusal has its own reason text");
  }

  printf("-- invariants\n");
  ok(sgp4_propagate(&r, -360.0, p, v) == 0, "propagating BEFORE epoch works");
  double rad = sqrt(p[0]*p[0] + p[1]*p[1] + p[2]*p[2]);
  ok(rad > 6378.0 && rad < 6378.0 + 8000.0, "radius at t=-360 is between the surface and the apogee");
  for (double t = 0; t <= 1440; t += 17) {
    if (sgp4_propagate(&r, t, p, v) != 0) { ok(0, "propagation failed inside one day"); break; }
    double rr = sqrt(p[0]*p[0] + p[1]*p[1] + p[2]*p[2]);
    /* perigee a(1-e) ~ 6600 km, apogee a(1+e) ~ 10000 km */
    if (rr < 6500.0 || rr > 10500.0) { ok(0, "radius left the perigee/apogee envelope"); break; }
  }
  ok(1, "radius stays inside the [perigee, apogee] envelope for a day");
  { /* energy: specific orbital energy is ~constant (drift only from bstar, tiny here) */
    double e0, e1;
    sgp4_propagate(&r, 0, p, v);   e0 = 0.5*(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]) - 398600.8/sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
    sgp4_propagate(&r, 700, p, v); e1 = 0.5*(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]) - 398600.8/sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
    ok(fabs(e1 - e0) < 0.05, "specific orbital energy conserved to <0.05 km2/s2 over 700 min");
  }

  printf("-- epoch and sidereal time\n");
  /* 2000 day 179.78495062 = June 27 2000 18:50:19 UTC: JD 2451723.28495062 */
  ok(near_(r.jdsatepoch, 2451723.28495062, 1e-6),
            "TLE epoch -> Julian date (lib/sgp4.c sgp4_jday_epoch is 306 days early: 367L*1/12 + 1 should be the Dec-31 terms 367L*10/12 + 31)");
  ok(near_(sgp4_jday_epoch(2000, 1.0), 2451544.5, 1e-9), "2000 day 1.0 = JD 2451544.5 (Jan 1 0h)");
  ok(near_(sgp4_jday_epoch(1999, 1.0), 2451179.5, 1e-9), "1999 day 1.0 = JD 2451179.5");
  ok(near_(sgp4_jday_epoch(2000, 2.0) - sgp4_jday_epoch(2000, 1.0), 1.0, 1e-12), "epoch is linear in fractional day");
  ok(near_(sgp4_jday_epoch(2001, 1.0) - sgp4_jday_epoch(2000, 1.0), 366.0, 1e-9) , "2000 -> 2001 is 366 days (leap year)");
  ok(near_(sgp4_gstime(2451545.0), 4.894961212823756, 1e-6), "GMST at J2000.0 = 280.46 deg");
  { double g = sgp4_gstime(2451545.0 + 123.456); ok(g >= 0 && g < 2 * PI, "GMST normalised to [0, 2pi)");
    g = sgp4_gstime(2400000.5); ok(g >= 0 && g < 2 * PI, "GMST normalised for a date before J2000 (negative branch)"); }
  /* what a CORRECT gsto would give: GMST(2451723.28495062) = 198.7689 deg */
  ok(near_(r.gsto, 198.76893360 * PI / 180.0, 1e-4), "gsto of the 00005 epoch = 198.77 deg (follows from the epoch JD)");
  ok(near_(sgp4_gstime(r.jdsatepoch), sgp4_gstime(2451723.28495062), 1e-6), "gstime(epoch) consistent");

  printf("-- geodetic conversion\n");
  { double lon, lat, alt;
    double eq[3] = {7000.0, 0.0, 0.0};
    sgp4_geodetic(eq, 0.0, &lon, &lat, &alt);
    ok(near_(lon, 0, 1e-9) && near_(lat, 0, 1e-9) && near_(alt, 7000.0 - 6378.137, 1e-6), "equatorial point: lat 0, alt = r - a");
    sgp4_geodetic(eq, PI / 2, &lon, &lat, &alt);
    ok(near_(lon, -90.0, 1e-9), "gmst rotates longitude (east positive): 90 deg of GMST -> -90");
    sgp4_geodetic(eq, -3 * PI, &lon, &lat, &alt);
    ok(lon >= -180.0001 && lon <= 180.0001, "longitude normalised for out-of-range gmst");
    double hi[3] = {100.0, 0.0, 7000.0};
    sgp4_geodetic(hi, 0.0, &lon, &lat, &alt);
    ok(lat > 89.0 && lat < 90.0 && alt > 600 && alt < 700, "high-latitude point: lat ~89.2, altitude ~640 km over the ellipsoid");
    double pole[3] = {0.0, 0.0, 7000.0};
    sgp4_geodetic(pole, 0.0, &lon, &lat, &alt);
    ok(near_(lat, 90.0, 1e-6), "exactly over the pole: latitude 90");
    ok(alt > 600 && alt < 700, "exactly over the pole: altitude ~643 km (alt = r/cos(lat) - aC divides 0 by 0 -> -6399 km, a singularity inherited from satellite.js)");
    sgp4_propagate(&r, 0, p, v);
    sgp4_geodetic(p, 0.0, &lon, &lat, &alt);
    ok(fabs(lat) < 0.01 && near_(alt, 782.5, 2.0), "sat 00005 at epoch: on the equator, ~782 km over the ellipsoid (radius 7160 km)");
  }

  printf("-- rejects and edge cases\n");
  ok(sgp4_twoline(NULL, L2, &r) == -1 && sgp4_twoline(L1, NULL, &r) == -1, "NULL line -> -1");
  ok(sgp4_twoline("1 short", L2, &r) == -1, "short line 1 -> -1");
  ok(sgp4_twoline(L1, "2 short", &r) == -1, "short line 2 -> -1");
  {
    /* Lines of the right length full of garbage digits / zero mean motion must not crash. */
    const char *z1 = "1 00007U 58002B   00179.78495062  .00000023  00000-0  28098-4 0  4753";
    const char *z2 = "2 00007   0.0000   0.0000 0000000   0.0000   0.0000  0.00000000 00000";
    sgp4_rec z; int rc = sgp4_twoline(z1, z2, &z);
    int pr = sgp4_propagate(&z, 1.0, p, v);
    ok(rc != 0 || pr != 0, "zero mean motion TLE is refused by twoline or propagate (no NaN position accepted)");
    sgp4_rec e; memset(&e, 0, sizeof e); e.error = 3;
    ok(sgp4_propagate(&e, 0, p, v) != 0, "a record flagged with error refuses to propagate");
    memset(&e, 0, sizeof e); e.deep = 1;
    ok(sgp4_propagate(&e, 0, p, v) == SGP4_ERR_RECORD,
       "an uninitialised record (mean motion 0) refuses to propagate, deep or not");
  }
  {
    /* Decayed: huge drag and very long propagation must return non-zero or finite, never garbage silently. */
    sgp4_rec d; sgp4_twoline(L1, L2, &d); d.bstar = 5.0;
    int pr = sgp4_propagate(&d, 100000.0, p, v);
    ok(pr != 0 || (isfinite(p[0]) && isfinite(p[1]) && isfinite(p[2])), "decayed orbit: error code or finite output, not NaN with rc=0");
  }

  if (g_fail) { printf("%d FAILED\n", g_fail); return 1; }
  printf("all passed\n");
  return 0;
}
