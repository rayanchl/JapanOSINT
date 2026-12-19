/**
 * OSIRIS — what an aircraft looks like: ICAO type code → family, name, size.
 *
 * The transponder (and the registry behind /api/world/aviation/aircraft) gives
 * an ICAO type code: A20N, B788, CRJ9, AT76, H60. Each code names a design with
 * a published length and wingspan, and designs fall into a few families that
 * share a shape (narrow-body twin, wide-body twin, four-engined jumbo, regional
 * jet, rear-engined jet, turboprop, light single, helicopter, fighter, airlifter).
 *
 * Ported from OSIRIS src/lib/aircraft-models.ts (MIT): the type table, family
 * defaults and prefix patterns only — the three.js model builder is not ported.
 */

/** Type code → [family, name, length m, span m (rotor diameter for helicopters), extra?]. */
const TYPES = {
  A318: ['narrowbody', 'Airbus A318', 31.4, 34.1], A319: ['narrowbody', 'Airbus A319', 33.8, 35.8],
  A320: ['narrowbody', 'Airbus A320', 37.6, 35.8], A321: ['narrowbody', 'Airbus A321', 44.5, 35.8],
  A19N: ['narrowbody', 'Airbus A319neo', 33.8, 35.8], A20N: ['narrowbody', 'Airbus A320neo', 37.6, 35.8],
  A21N: ['narrowbody', 'Airbus A321neo', 44.5, 35.8],
  B736: ['narrowbody', 'Boeing 737-600', 31.2, 34.3], B737: ['narrowbody', 'Boeing 737-700', 33.6, 35.8],
  B738: ['narrowbody', 'Boeing 737-800', 39.5, 35.8], B739: ['narrowbody', 'Boeing 737-900', 42.1, 35.8],
  B37M: ['narrowbody', 'Boeing 737 MAX 7', 35.6, 35.9], B38M: ['narrowbody', 'Boeing 737 MAX 8', 39.5, 35.9],
  B39M: ['narrowbody', 'Boeing 737 MAX 9', 42.2, 35.9], B3XM: ['narrowbody', 'Boeing 737 MAX 10', 43.8, 35.9],
  B752: ['narrowbody', 'Boeing 757-200', 47.3, 38.1], B753: ['narrowbody', 'Boeing 757-300', 54.4, 38.1],
  BCS1: ['narrowbody', 'Airbus A220-100', 35.0, 35.1], BCS3: ['narrowbody', 'Airbus A220-300', 38.7, 35.1],
  C919: ['narrowbody', 'COMAC C919', 38.9, 35.8],
  A306: ['widebody', 'Airbus A300-600', 54.1, 44.8], A310: ['widebody', 'Airbus A310', 46.7, 43.9],
  A332: ['widebody', 'Airbus A330-200', 58.8, 60.3], A333: ['widebody', 'Airbus A330-300', 63.7, 60.3],
  A338: ['widebody', 'Airbus A330-800', 58.8, 64.0], A339: ['widebody', 'Airbus A330-900', 63.7, 64.0],
  A359: ['widebody', 'Airbus A350-900', 66.8, 64.8], A35K: ['widebody', 'Airbus A350-1000', 73.8, 64.8],
  B762: ['widebody', 'Boeing 767-200', 48.5, 47.6], B763: ['widebody', 'Boeing 767-300', 54.9, 47.6],
  B764: ['widebody', 'Boeing 767-400', 61.4, 51.9], B772: ['widebody', 'Boeing 777-200', 63.7, 60.9],
  B77L: ['widebody', 'Boeing 777-200LR', 63.7, 64.8], B77W: ['widebody', 'Boeing 777-300ER', 73.9, 64.8],
  B778: ['widebody', 'Boeing 777-8', 70.9, 71.8], B779: ['widebody', 'Boeing 777-9', 76.7, 71.8],
  B788: ['widebody', 'Boeing 787-8', 56.7, 60.1], B789: ['widebody', 'Boeing 787-9', 62.8, 60.1],
  B78X: ['widebody', 'Boeing 787-10', 68.3, 60.1], MD11: ['widebody', 'McDonnell Douglas MD-11', 61.6, 51.7],
  A343: ['quad', 'Airbus A340-300', 63.7, 60.3], A346: ['quad', 'Airbus A340-600', 75.4, 63.5],
  A388: ['quad', 'Airbus A380', 72.7, 79.8], B744: ['quad', 'Boeing 747-400', 70.7, 64.4],
  B748: ['quad', 'Boeing 747-8', 76.3, 68.4], B742: ['quad', 'Boeing 747-200', 70.6, 59.6],
  K35R: ['quad', 'Boeing KC-135R Stratotanker', 41.5, 39.9, { military: true }], E3TF: ['quad', 'Boeing E-3 Sentry', 46.6, 44.4, { military: true }],
  E170: ['regional', 'Embraer E170', 29.9, 26.0], E75L: ['regional', 'Embraer E175', 31.7, 26.0],
  E75S: ['regional', 'Embraer E175', 31.7, 26.0], E175: ['regional', 'Embraer E175', 31.7, 26.0],
  E190: ['regional', 'Embraer E190', 36.2, 28.7], E195: ['regional', 'Embraer E195', 38.7, 28.7],
  E290: ['regional', 'Embraer E190-E2', 36.3, 33.7], E295: ['regional', 'Embraer E195-E2', 41.5, 35.1],
  E135: ['rearjet', 'Embraer ERJ-135', 26.3, 20.0], E145: ['rearjet', 'Embraer ERJ-145', 29.9, 20.0],
  E35L: ['rearjet', 'Embraer Legacy 600', 26.3, 21.2],
  CRJ2: ['rearjet', 'Bombardier CRJ200', 26.8, 21.2], CRJ7: ['rearjet', 'Bombardier CRJ700', 32.5, 23.2],
  CRJ9: ['rearjet', 'Bombardier CRJ900', 36.2, 24.9], CRJX: ['rearjet', 'Bombardier CRJ1000', 39.1, 26.2],
  CL30: ['rearjet', 'Bombardier Challenger 300', 20.9, 19.5], CL35: ['rearjet', 'Bombardier Challenger 350', 20.9, 21.0],
  CL60: ['rearjet', 'Bombardier Challenger 600', 20.9, 19.6], GLEX: ['rearjet', 'Bombardier Global Express', 30.3, 28.7],
  GL7T: ['rearjet', 'Bombardier Global 7500', 33.8, 31.7], GLF4: ['rearjet', 'Gulfstream IV', 26.9, 23.7],
  GLF5: ['rearjet', 'Gulfstream V', 29.4, 28.5], GLF6: ['rearjet', 'Gulfstream G650', 30.4, 30.4],
  C56X: ['rearjet', 'Cessna Citation Excel', 15.8, 17.2], C68A: ['rearjet', 'Cessna Citation Latitude', 18.9, 22.0],
  C700: ['rearjet', 'Cessna Citation Longitude', 22.3, 20.6], C525: ['rearjet', 'Cessna CitationJet', 13.0, 14.3],
  E55P: ['rearjet', 'Embraer Phenom 300', 15.6, 16.2], E50P: ['rearjet', 'Embraer Phenom 100', 12.8, 12.3],
  F2TH: ['rearjet', 'Dassault Falcon 2000', 20.2, 21.4], FA7X: ['rearjet', 'Dassault Falcon 7X', 23.2, 26.2],
  FA8X: ['rearjet', 'Dassault Falcon 8X', 24.5, 26.3], LJ45: ['rearjet', 'Learjet 45', 17.7, 14.6],
  PC24: ['rearjet', 'Pilatus PC-24', 16.9, 17.0],
  AT43: ['turboprop', 'ATR 42', 22.7, 24.6], AT45: ['turboprop', 'ATR 42-500', 22.7, 24.6],
  AT72: ['turboprop', 'ATR 72', 27.2, 27.1], AT75: ['turboprop', 'ATR 72-500', 27.2, 27.1],
  AT76: ['turboprop', 'ATR 72-600', 27.2, 27.1], DH8A: ['turboprop', 'De Havilland Dash 8-100', 22.3, 25.9],
  DH8C: ['turboprop', 'De Havilland Dash 8-300', 25.7, 27.4], DH8D: ['turboprop', 'De Havilland Dash 8-400', 32.8, 28.4],
  SF34: ['turboprop', 'Saab 340', 19.7, 21.4], D328: ['turboprop', 'Dornier 328', 21.3, 21.0],
  PC12: ['single-prop', 'Pilatus PC-12', 14.4, 16.3], C208: ['single-prop', 'Cessna 208 Caravan', 11.5, 15.9],
  TBM9: ['single-prop', 'Daher TBM 900', 10.7, 12.8], TBM7: ['single-prop', 'Daher TBM 700', 10.6, 12.7],
  C150: ['light-high', 'Cessna 150', 7.3, 10.2], C152: ['light-high', 'Cessna 152', 7.3, 10.2],
  C172: ['light-high', 'Cessna 172 Skyhawk', 8.3, 11.0], C182: ['light-high', 'Cessna 182 Skylane', 8.8, 11.0],
  C206: ['light-high', 'Cessna 206', 8.6, 11.0],
  P28A: ['light-low', 'Piper PA-28', 7.3, 10.7], P28B: ['light-low', 'Piper PA-28', 7.3, 10.7],
  PA32: ['light-low', 'Piper PA-32', 8.4, 11.0], SR20: ['light-low', 'Cirrus SR20', 7.9, 11.7],
  SR22: ['light-low', 'Cirrus SR22', 7.9, 11.7], DA40: ['light-low', 'Diamond DA40', 8.1, 11.9],
  BE36: ['light-low', 'Beechcraft Bonanza', 8.4, 10.2], M20P: ['light-low', 'Mooney M20', 7.5, 11.0],
  H60: ['helicopter', 'Sikorsky UH-60 Black Hawk', 19.8, 16.4, { military: true }], S76: ['helicopter', 'Sikorsky S-76', 16.0, 13.4],
  S92: ['helicopter', 'Sikorsky S-92', 20.9, 17.2], EC35: ['helicopter', 'Airbus H135', 12.2, 10.2],
  EC45: ['helicopter', 'Airbus H145', 13.6, 11.0], EC30: ['helicopter', 'Airbus H130', 12.6, 10.7],
  AS50: ['helicopter', 'Airbus H125', 12.9, 10.7], AS65: ['helicopter', 'Airbus AS365 Dauphin', 13.7, 11.9],
  A139: ['helicopter', 'Leonardo AW139', 16.7, 13.8], A169: ['helicopter', 'Leonardo AW169', 14.7, 12.1],
  B06: ['helicopter', 'Bell 206', 11.9, 10.2], B407: ['helicopter', 'Bell 407', 12.7, 10.7],
  B429: ['helicopter', 'Bell 429', 13.1, 11.0], R44: ['helicopter', 'Robinson R44', 11.7, 10.1],
  R22: ['helicopter', 'Robinson R22', 8.8, 7.7], H64: ['helicopter', 'Boeing AH-64 Apache', 17.7, 14.6, { military: true }],
  CH47: ['helicopter', 'Boeing CH-47 Chinook', 30.1, 18.3, { military: true }],
  F15: ['fighter', 'McDonnell Douglas F-15', 19.4, 13.0, { twinFin: true }],
  F16: ['fighter', 'General Dynamics F-16', 15.1, 9.4], F18H: ['fighter', 'Boeing F/A-18 Super Hornet', 18.3, 13.6, { twinFin: true }],
  F18S: ['fighter', 'Boeing F/A-18 Super Hornet', 18.3, 13.6, { twinFin: true }], F35: ['fighter', 'Lockheed Martin F-35', 15.7, 10.7, { twinFin: true }],
  F22: ['fighter', 'Lockheed Martin F-22', 18.9, 13.6, { twinFin: true }], EUFI: ['fighter', 'Eurofighter Typhoon', 16.0, 11.0],
  RFAL: ['fighter', 'Dassault Rafale', 15.3, 10.9], GRIF: ['fighter', 'Saab Gripen', 14.1, 8.4],
  T38: ['fighter', 'Northrop T-38 Talon', 14.1, 7.7], HAWK: ['fighter', 'BAE Hawk', 12.4, 9.9],
  C17: ['airlifter', 'Boeing C-17 Globemaster III', 53.0, 51.8], C5M: ['airlifter', 'Lockheed C-5 Galaxy', 75.3, 67.9],
  C130: ['airlifter', 'Lockheed C-130 Hercules', 29.8, 40.4, { props: true }],
  C30J: ['airlifter', 'Lockheed C-130J Hercules', 29.8, 40.4, { props: true }],
  A400: ['airlifter', 'Airbus A400M Atlas', 45.1, 42.4, { props: true }], IL76: ['airlifter', 'Ilyushin Il-76', 46.6, 50.5],
};

/** A family's look when the type is not in the table: name and typical size. */
const FAMILY_DEFAULTS = {
  narrowbody: ['Narrow-body airliner', 38, 35], widebody: ['Wide-body airliner', 63, 61],
  quad: ['Four-engined airliner', 70, 64], regional: ['Regional jet', 33, 27], rearjet: ['Business jet', 20, 20],
  turboprop: ['Turboprop airliner', 27, 27], 'single-prop': ['Single-engined turboprop', 12, 15],
  'light-high': ['Light aircraft', 8.3, 11], 'light-low': ['Light aircraft', 7.8, 11], helicopter: ['Helicopter', 13, 11],
  fighter: ['Fighter jet', 16, 11], airlifter: ['Military transport', 45, 45],
};

/** Families by type-code pattern, for codes the table does not list. */
const PREFIXES = [
  [/^A3[45]\d|^A38/, 'quad'], [/^A3[0-3]|^A35|^B7[6-8]|^B77|^MD1/, 'widebody'], [/^B74/, 'quad'],
  [/^A3|^B7[0-5]|^B3\dM|^BCS|^MD[89]|^B71/, 'narrowbody'],
  // The ERJ-135/140/145 carry their engines at the back; the E-Jets under the wing.
  [/^E1[34]\d/, 'rearjet'], [/^E1[5-9]\d|^E1\d[A-Z]|^E[2-9]\d\d$|^E7/, 'regional'], [/^CRJ|^C5\d|^C6\d|^C7\d|^CL\d|^GL|^F[29]|^FA\d|^LJ|^E5\dP|^PRM|^HDJT|^C25/, 'rearjet'],
  [/^AT\d|^DH8|^SF34|^JS|^D32|^E12|^SW/, 'turboprop'], [/^PC12|^C20[58]|^TBM|^KODI|^PC6|^M600/, 'single-prop'],
  [/^C1\d\d$|^C2[01]\d$/, 'light-high'], [/^P[A2]\d|^SR\d|^DA\d|^BE\d|^M20/, 'light-low'],
  [/^H\d|^EC\d|^AS\d|^A1\d\d|^B[0-4]\d\d?$|^R[24]\d$|^S\d\d$|^MI\d|^UH|^CH\d|^NH9/, 'helicopter'],
  [/^F\d|^EUFI|^TYPH|^RFAL|^GRIF|^T\d\d$|^SU\d|^MIG|^J\d\d/, 'fighter'], [/^C1[37]|^C5|^A40|^IL7|^AN\d/, 'airlifter'],
];

/**
 * Looks up an ICAO type code.
 * @param {string|null|undefined} typeCode e.g. "B738"
 * @returns {{family: string, name: string, length_m: number, span_m: number, true_size: boolean, military?: boolean, props?: boolean, twin_fin?: boolean} | null}
 *   null when the code is empty or matches neither the table nor a family pattern.
 *   `true_size` is false when length/span are the family's typical figures.
 */
export function lookupAircraftModel(typeCode) {
  const code = String(typeCode ?? '').trim().toUpperCase();
  if (!code) return null;
  const known = TYPES[code];
  if (known) {
    const [family, name, length_m, span_m, extra] = known;
    return {
      family, name, length_m, span_m, true_size: true,
      ...(extra?.military ? { military: true } : {}),
      ...(extra?.props ? { props: true } : {}),
      ...(extra?.twinFin ? { twin_fin: true } : {}),
    };
  }
  const match = PREFIXES.find(([re]) => re.test(code));
  if (!match) return null;
  const family = match[1];
  const [name, length_m, span_m] = FAMILY_DEFAULTS[family];
  return {
    family, name, length_m, span_m, true_size: false,
    ...(family === 'airlifter' && /^C1[3]|^A40/.test(code) ? { props: true } : {}),
  };
}

export const AIRCRAFT_FAMILIES = Object.keys(FAMILY_DEFAULTS);
