import { describe, expect, it } from 'vitest';
import {
  aftershockRadiusKm, beachballMask, depthY, faultType, isQuakeFeature, mmiRoman, mmiWord, normalizeQuake,
  shakePx, shindoClass, topContour,
} from './quakeMath.js';
import {
  MAX_DEAD_RECKON_S, blend, createGlider, deadReckon, fixFromFeature, greatCircle, isAircraftFeature,
  readLiveFix, routeLines, routeProgress, travel,
} from './aircraftLive.js';
import { baseFovDeg, footprintKm, fovAtZoom, zoomForWidth } from './satelliteView.js';
import {
  compressedElevationM, displayAltitudeM, formatPeriod, isSatelliteFeature, periodMinutes, regime, satState, satrecFromTle,
} from './satelliteMath.js';
import { countryRows, createDoubleRightDetector, formatDistance, rowDetail } from './dossier.js';

const ISS1 = '1 25544U 98067A   26108.50000000  .00016717  00000-0  10270-3 0  9000';
const ISS2 = '2 25544  51.6400 180.0000 0006000   0.0000 180.0000 15.50000000100000';

describe('quakeMath', () => {
  it('MMI words and numerals', () => {
    expect(mmiRoman(6.75)).toBe('VII');
    expect(mmiWord(5)).toBe('moderate');
    expect(mmiRoman(0.2)).toBe('');
  });
  it('fault type from rake', () => {
    expect(faultType(0)).toBe('Strike-slip');
    expect(faultType(90)).toBe('Reverse (thrust)');
    expect(faultType(-90)).toBe('Normal');
  });
  it('beachball of a pure thrust has compression at the centre', () => {
    const m = beachballMask(0, 45, 90, 21);
    expect(m[10 * 21 + 10]).toBe(1);
    expect(m[0]).toBe(0);
  });
  it('depth, aftershock radius, shake amplitude', () => {
    expect(depthY(0, 24, 56)).toBe(24);
    expect(depthY(700, 24, 56)).toBe(80);
    expect(aftershockRadiusKm(9)).toBe(250);
    expect(aftershockRadiusKm(3)).toBe(15);
    expect(shakePx(9)).toBe(9);
    expect(shakePx(2)).toBe(1.5);
  });
  it('topContour', () => {
    expect(topContour({ features: [{ properties: { value: 4.5 } }, { properties: { value: 6 } }] })).toBe(6);
    expect(topContour({ features: [] })).toBeUndefined();
  });
  it('shindo classes', () => {
    expect(shindoClass('5-').label).toBe('5弱');
    expect(shindoClass('6強').key).toBe('6+');
    expect(shindoClass(5.5).key).toBe('5+');
    expect(shindoClass('x')).toBeNull();
  });
  it('normalizes USGS and JMA features', () => {
    const u = normalizeQuake({ geometry: { type: 'Point', coordinates: [142.1, 38.2, 30] }, properties: { usgs_id: 'us7000abcd', mag: 6.1, depth_km: 30, time: 1764000000000, detail_url: 'https://earthquake.usgs.gov/x.geojson' } }, 'worldQuakes');
    expect(u.kind).toBe('usgs');
    expect(u.detailUrl).toMatch(/usgs/);
    expect(u.time).toBe(1764000000000);
    const j = normalizeQuake({ geometry: { type: 'Point', coordinates: [130.6, 32.5] }, properties: { name: '熊本県熊本地方', magnitude: 4.5, intensity: '4', time: '2026-12-03T13:01:00+09:00', source: 'jma_bosai' } }, 'jmaIntensity');
    expect(j.kind).toBe('jma');
    expect(j.place).toBe('熊本県熊本地方');
    expect(j.time).toBe(Date.parse('2026-12-03T04:01:00Z'));
    expect(j.seed).toBe(false);
  });
  it('detects quakes by properties across layers', () => {
    expect(isQuakeFeature({ usgs_id: 'x' }, 'someMergedLayer')).toBe(true);
    expect(isQuakeFeature({ magnitude: 3, earthquake_id: 'e' }, 'earthquakes')).toBe(true);
    expect(isQuakeFeature({ magnitude: 3, max_intensity: '2' }, 'other')).toBe(true);
    expect(isQuakeFeature({ name: 'park' }, 'nationalParks')).toBe(false);
    expect(isQuakeFeature({ icao24: 'abc123', mag: 1 }, 'flightAdsb')).toBe(false);
  });
});

describe('aircraftLive', () => {
  it('reads the aviation builder /live shape', () => {
    const f = readLiveFix({ hex: 'ABC123', lat: 35, lon: 139, alt_ft: 30000, gs_kt: 450, track: 90, seen_s: 2, on_ground: false }, 10_000);
    expect(f.hex).toBe('abc123');
    expect(f.lng).toBe(139);
    expect(f.at).toBe(8000);
    expect(readLiveFix({ hex: 'abc123', lat: 100, lon: 0 })).toBeNull();
  });
  it('fixFromFeature handles flightAdsb and worldAircraft', () => {
    const a = fixFromFeature({ icao24: '84a1b2', callsign: 'JAL123 ', aircraft_type: 'B789', altitude_ft: 35000, ground_speed_knots: 480, heading: 45, last_contact: 1700000000 }, [139, 35]);
    expect(a.hex).toBe('84a1b2');
    expect(a.callsign).toBe('JAL123');
    expect(a.at).toBe(1700000000000);
    const w = fixFromFeature({ hex: 'A1B2C3', type: 'A320', alt_ft: 1000, gs_kt: 140, track: 270, seen_s: 5 }, [0, 51], { dataAt: 50_000 });
    expect(w.at).toBe(45_000);
    expect(w.typeCode).toBe('A320');
  });
  it('dead-reckons along track and holds stale fixes', () => {
    const fix = { lat: 0, lng: 0, altFt: 30000, onGround: false, gsKt: 360, trackDeg: 90, vertRateFpm: 600, at: 0 + 1 };
    const s = deadReckon(fix, 1 + 60_000);
    // 360 kt for 60 s = 6 nm = 11.1 km ≈ 0.1° of longitude at the equator
    expect(s.lng).toBeCloseTo(0.0999, 3);
    expect(s.altFt).toBeCloseTo(30600, 5);
    const stale = deadReckon(fix, 1 + (MAX_DEAD_RECKON_S + 10) * 1000);
    expect(stale.lng).toBe(0);
    expect(deadReckon({ ...fix, at: 0 }, 5000).lng).toBe(0);
  });
  it('travel and blend wrap the antimeridian', () => {
    expect(travel(0, 179.99, 90, 5000).lng).toBeLessThan(-179);
    expect(Math.abs(blend({ lat: 0, lng: 179 }, { lat: 0, lng: -179 }, 0.5).lng)).toBeCloseTo(180, 5);
  });
  it('glider eases from the drawn position onto a new fix', () => {
    const g = createGlider({ lat: 0, lng: 0, altFt: 0, onGround: true, gsKt: 0, trackDeg: 0, vertRateFpm: null, at: 1000 }, 1000);
    expect(g.setFix({ lat: 0, lng: 1, at: 2000 }, 2000)).toBe(true);
    const mid = g.positionAt(3000).lng;
    expect(mid).toBeGreaterThan(0);
    expect(mid).toBeLessThan(1);
    expect(g.positionAt(4100).lng).toBe(1);
    expect(g.setFix({ lat: 0, lng: 2, at: 500 }, 5000)).toBe(false);
  });
  it('great circle, route lines and progress', () => {
    const gc = greatCircle([170, 0], [-170, 0], 4);
    expect(gc[gc.length - 1][0]).toBeCloseTo(190, 5);
    const fc = routeLines({ lat: 35.5, lon: 139.8 }, { lat: 40, lng: -170 }, { lat: 21.3, lon: -157.9 });
    expect(fc.features).toHaveLength(2);
    expect(fc.features[0].geometry.coordinates.at(-1)[0]).toBeCloseTo(-170, 3);
    expect(routeProgress({ lat: 0, lon: 0 }, { lat: 0, lng: 5 }, { lat: 0, lon: 10 })).toBeCloseTo(0.5, 5);
    expect(routeProgress(null, { lat: 0, lng: 0 }, null)).toBeNull();
  });
  it('detects aircraft by properties', () => {
    expect(isAircraftFeature({ hex: 'abc123', callsign: 'X' }, 'mergedLayer')).toBe(true);
    expect(isAircraftFeature({}, 'flightAdsb')).toBe(true);
    expect(isAircraftFeature({ icao24: 'abc123', mmsi: 1 }, 'x')).toBe(false);
    expect(isAircraftFeature({ hex: 'zz' }, 'x')).toBe(false);
  });
});

describe('satellite view and altitude', () => {
  it('ISS 1x lens covers ~490 km', () => {
    const w = footprintKm(420, fovAtZoom(baseFovDeg(420), 1));
    expect(w).toBeGreaterThan(450);
    expect(w).toBeLessThan(520);
  });
  it('GEO lens fits the disk', () => {
    expect(baseFovDeg(35786)).toBeLessThan(60);
    expect(footprintKm(35786, baseFovDeg(35786))).toBeGreaterThan(15000);
  });
  it('zoomForWidth is clamped', () => {
    expect(zoomForWidth(0.001, 0, 300)).toBe(18);
    expect(zoomForWidth(1e6, 0, 300)).toBe(0);
  });
  it('display altitude modes', () => {
    expect(compressedElevationM(150)).toBeCloseTo(620_000, 0);
    expect(compressedElevationM(36000)).toBeCloseTo(2_500_000, 0);
    expect(displayAltitudeM(400, 'true')).toBe(400_000);
    expect(displayAltitudeM(400, 'ground')).toBe(0);
    expect(displayAltitudeM(400, 'x0.25')).toBe(100_000);
    expect(displayAltitudeM(-1, 'true')).toBe(0);
  });
  it('propagates the ISS TLE', () => {
    const rec = satrecFromTle(ISS1, ISS2);
    const s = satState(rec, new Date('2026-04-18T12:00:00Z'));
    expect(s.altKm).toBeGreaterThan(250);
    expect(s.altKm).toBeLessThan(500);
    expect(s.speedKmS).toBeGreaterThan(7);
    expect(s.headingDeg).toBeGreaterThanOrEqual(0);
    expect(periodMinutes(rec)).toBeCloseTo(1440 / 15.5, 1);
    expect(formatPeriod(92.9)).toBe('92.9 min');
    expect(formatPeriod(1436)).toBe('23h 56m');
    expect(regime(35786).label).toBe('GEO');
    expect(satrecFromTle('junk', 'junk')).toBeNull();
    expect(isSatelliteFeature({ tle_line1: ISS1, tle_line2: ISS2 }, 'x')).toBe(true);
  });
});

describe('dossier helpers', () => {
  it('double right-click: two within 400 ms and near each other', () => {
    const feed = createDoubleRightDetector();
    expect(feed({ at: 0, x: 10, y: 10 })).toBe(false);
    expect(feed({ at: 300, x: 12, y: 11 })).toBe(true);
    expect(feed({ at: 400, x: 12, y: 11 })).toBe(false);
    expect(feed({ at: 900, x: 12, y: 11 })).toBe(false);
    expect(feed({ at: 1000, x: 80, y: 11 })).toBe(false);
    expect(feed({ at: 1100, x: 0, y: 0, touch: true })).toBe(true);
  });
  it('formats distances and rows', () => {
    expect(formatDistance(0.25)).toBe('250 m');
    expect(formatDistance(3.21)).toBe('3.2 km');
    expect(formatDistance(1234)).toBe('1,234 km');
    expect(rowDetail({ mag: 4.23, time: 1700000000000 })).toBe('M4.2 · 2023-11-14 22:13Z');
  });
  it('country rows accept flat and OSIRIS-shaped facts', () => {
    const flat = countryRows({ capital: 'Tokyo', population: 124000000, languages: ['Japanese'] });
    expect(flat).toContainEqual(['Capital', 'Tokyo']);
    expect(flat).toContainEqual(['Population', '124.0 M']);
    const nested = countryRows({ country: { capital: 'Paris' }, head_of_state: { name: 'X', position: 'President' } });
    expect(nested).toContainEqual(['Head of state', 'X (President)']);
    expect(countryRows(null)).toEqual([]);
  });
});

describe('merged layers', () => {
  it('a USGS event folded into a JMA record runs both branches', () => {
    const q = normalizeQuake({ geometry: { type: 'Point', coordinates: [142, 38] }, properties: {
      earthquake_id: '20261203130150', magnitude: 6, max_intensity: '5-', timestamp: '2026-12-03T13:01:00+09:00', source: 'jma',
      usgs_id: 'us1', mag: 6.1, time: '2026-12-03T04:01:05Z', detail_url: 'https://earthquake.usgs.gov/d.geojson',
    } }, 'earthquakes');
    expect(q.kind).toBe('usgs');
    expect(q.jmaToo).toBe(true);
    expect(q.eid).toBe('20261203130150');
    expect(q.jmaTimeRaw).toBe('2026-12-03T13:01:00+09:00');
  });
});
