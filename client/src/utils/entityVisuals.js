// Single source of truth for entity-type rendering (chips, highlighter,
// graph, profile, search results). Mirrors the OSINTsaas EntityReviewPanel
// colour/icon maps, reskinned to JapanOSINT Tailwind tokens.
//
// Covers the whole taxonomy the analysis prompt asks the model for
// (native/core/prompts.c ENTITY_TYPES_PROMPT) plus the aliases older runs and
// OSINTsaas used. Unknown types fall back to a neutral tag.
//
// `sf` is the SF Symbol the iOS app draws for the same type
// (ios/JapanOsintApp/Search/EntityTypeIcons.swift `entityIcon(for:)`), and
// `icon` is its Lucide counterpart here. A test reads the Swift file and
// fails when the two drift apart. iOS ScreenKit `EntityStyle` reads that same
// Swift table. Chip colours carry a `light:` variant: the 300-weight text that
// reads on carbon is illegible on white.
import {
  LuUser, LuMail, LuGlobe, LuPhone, LuAtSign, LuBuilding2, LuMapPin, LuCar, LuPlane, LuShip,
  LuContainer, LuBitcoin, LuLandmark, LuArrowLeftRight, LuCreditCard, LuBanknote, LuNetwork,
  LuServer, LuRouter, LuGrid3X3, LuCable, LuClock, LuIdCard, LuBook, LuBadgeCheck, LuContact,
  LuPercent, LuHash, LuBug, LuKeyRound, LuTicket, LuFingerprint, LuFile, LuFileText, LuList,
  LuSmartphone, LuCpu, LuBarcode, LuQrCode, LuPackage, LuChartLine, LuCalendar, LuFlag, LuImage,
  LuSearch, LuCircleHelp, LuTag, LuSquareAsterisk, LuBinary,
} from 'react-icons/lu';

const C = {
  blue: { color: 'bg-blue-500/15 text-blue-300 border-blue-500/30 light:text-blue-700 light:bg-blue-500/10', dot: '#60a5fa' },
  green: { color: 'bg-green-500/15 text-green-300 border-green-500/30 light:text-green-700 light:bg-green-500/10', dot: '#4ade80' },
  purple: { color: 'bg-purple-500/15 text-purple-300 border-purple-500/30 light:text-purple-700 light:bg-purple-500/10', dot: '#c084fc' },
  yellow: { color: 'bg-yellow-500/15 text-yellow-300 border-yellow-500/30 light:text-yellow-700 light:bg-yellow-500/10', dot: '#facc15' },
  pink: { color: 'bg-pink-500/15 text-pink-300 border-pink-500/30 light:text-pink-700 light:bg-pink-500/10', dot: '#f472b6' },
  indigo: { color: 'bg-indigo-500/15 text-indigo-300 border-indigo-500/30 light:text-indigo-700 light:bg-indigo-500/10', dot: '#818cf8' },
  orange: { color: 'bg-orange-500/15 text-orange-300 border-orange-500/30 light:text-orange-700 light:bg-orange-500/10', dot: '#fb923c' },
  rose: { color: 'bg-rose-500/15 text-rose-300 border-rose-500/30 light:text-rose-700 light:bg-rose-500/10', dot: '#fb7185' },
  amber: { color: 'bg-amber-500/15 text-amber-300 border-amber-500/30 light:text-amber-700 light:bg-amber-500/10', dot: '#fbbf24' },
  sky: { color: 'bg-sky-500/15 text-sky-300 border-sky-500/30 light:text-sky-700 light:bg-sky-500/10', dot: '#38bdf8' },
  cyan: { color: 'bg-cyan-500/15 text-cyan-300 border-cyan-500/30 light:text-cyan-700 light:bg-cyan-500/10', dot: '#22d3ee' },
  emerald: { color: 'bg-emerald-500/15 text-emerald-300 border-emerald-500/30 light:text-emerald-700 light:bg-emerald-500/10', dot: '#34d399' },
  teal: { color: 'bg-teal-500/15 text-teal-300 border-teal-500/30 light:text-teal-700 light:bg-teal-500/10', dot: '#2dd4bf' },
  slate: { color: 'bg-slate-500/15 text-slate-300 border-slate-500/30 light:text-slate-700 light:bg-slate-500/10', dot: '#94a3b8' },
  red: { color: 'bg-red-500/15 text-red-300 border-red-500/30 light:text-red-700 light:bg-red-500/10', dot: '#f87171' },
  violet: { color: 'bg-violet-500/15 text-violet-300 border-violet-500/30 light:text-violet-700 light:bg-violet-500/10', dot: '#a78bfa' },
  gray: { color: 'bg-gray-500/15 text-gray-300 border-gray-500/30 light:text-gray-700 light:bg-gray-500/10', dot: '#9ca3af' },
};

// type -> [label, palette, Lucide icon, SF Symbol]
const DEFS = {
  // CORE
  email: ['Email', C.blue, LuMail, 'envelope'],
  ip: ['IP', C.green, LuServer, 'server.rack'],
  domain: ['Domain', C.purple, LuGlobe, 'globe'],
  url: ['URL', C.purple, LuGlobe, 'globe'],
  phone: ['Phone', C.yellow, LuPhone, 'phone'],
  username: ['Username', C.pink, LuAtSign, 'at'],
  person: ['Person', C.indigo, LuUser, 'person'],
  company: ['Company', C.orange, LuBuilding2, 'building.2'],
  address: ['Address', C.rose, LuMapPin, 'mappin.and.ellipse'],
  // TRANSPORT
  vehicle: ['Vehicle', C.amber, LuCar, 'car'],
  flight: ['Flight', C.sky, LuPlane, 'airplane'],
  vessel: ['Vessel', C.cyan, LuShip, 'ferry'],
  container: ['Container', C.cyan, LuContainer, 'shippingbox'],
  // FINANCIAL
  crypto: ['Crypto', C.emerald, LuBitcoin, 'bitcoinsign.circle'],
  iban: ['IBAN', C.emerald, LuLandmark, 'building.columns'],
  swift: ['SWIFT', C.emerald, LuArrowLeftRight, 'arrow.left.arrow.right'],
  credit_card: ['Card', C.emerald, LuCreditCard, 'creditcard'],
  bank_account: ['Bank account', C.emerald, LuBanknote, 'banknote'],
  // NETWORK
  dns: ['DNS', C.purple, LuNetwork, 'point.3.connected.trianglepath.dotted'],
  asn: ['ASN', C.teal, LuNetwork, 'network'],
  mac: ['MAC', C.teal, LuRouter, 'wifi.router'],
  subnet: ['Subnet', C.teal, LuGrid3X3, 'square.grid.3x3'],
  port: ['Port', C.teal, LuCable, 'cable.connector'],
  // LOCATION
  coordinates: ['Coords', C.rose, LuMapPin, 'mappin.and.ellipse'],
  timezone: ['Timezone', C.slate, LuClock, 'clock'],
  // IDENTITY
  ssn: ['SSN', C.violet, LuIdCard, 'person.text.rectangle'],
  passport: ['Passport', C.violet, LuBook, 'book.closed'],
  license: ['Licence', C.violet, LuBadgeCheck, 'checkmark.seal'],
  national_id: ['National ID', C.violet, LuContact, 'person.crop.rectangle'],
  tax_id: ['Tax ID', C.violet, LuPercent, 'percent'],
  // TECHNICAL
  hash: ['Hash', C.slate, LuHash, 'number'],
  cve: ['CVE', C.red, LuBug, 'ant'],
  api_key: ['API key', C.red, LuKeyRound, 'key'],
  jwt: ['JWT', C.red, LuTicket, 'ticket'],
  uuid: ['UUID', C.slate, LuBinary, 'number.circle'],
  file_path: ['File path', C.slate, LuFile, 'doc'],
  registry: ['Registry', C.slate, LuList, 'list.bullet.rectangle'],
  // DEVICE
  imei: ['IMEI', C.sky, LuSmartphone, 'iphone'],
  imsi: ['IMSI', C.sky, LuCpu, 'simcard'],
  serial: ['Serial', C.sky, LuBarcode, 'barcode'],
  barcode: ['Barcode', C.sky, LuBarcode, 'barcode'],
  qr: ['QR', C.sky, LuQrCode, 'qrcode'],
  // REFERENCE
  document: ['Document', C.amber, LuFileText, 'doc.text'],
  package: ['Package', C.orange, LuPackage, 'cube.box'],
  security: ['Security', C.green, LuChartLine, 'chart.line.uptrend.xyaxis'],
  date: ['Date', C.slate, LuCalendar, 'calendar'],
  country: ['Country', C.rose, LuFlag, 'flag'],
  identifier: ['Identifier', C.slate, LuFingerprint, 'touchid'],
  // OTHER
  image: ['Image', C.pink, LuImage, 'photo'],
  keyword: ['Keyword', C.gray, LuSearch, 'magnifyingglass'],
  unknown: ['Unknown', C.gray, LuCircleHelp, 'questionmark.circle'],
  // Legacy spelling still found in stored runs (SEC filer id)
  cik: ['CIK', C.orange, LuSquareAsterisk, 'number.square'],
};

/** Spellings that mean one of the types above. */
export const ENTITY_TYPE_ALIASES = {
  name: 'person', person_name: 'person',
  organization: 'company', organisation: 'company', org: 'company',
  location: 'address', coords: 'coordinates',
  cryptocurrency: 'crypto', crypto_address: 'crypto',
};

/** Every canonical type the analysis prompt can emit (prompts.c). */
export const PROMPT_ENTITY_TYPES = [
  'email', 'ip', 'domain', 'phone', 'username', 'person', 'company', 'address', 'url',
  'vehicle', 'flight', 'vessel', 'container',
  'crypto', 'iban', 'swift', 'credit_card', 'bank_account',
  'dns', 'asn', 'mac', 'subnet', 'port',
  'coordinates', 'timezone',
  'ssn', 'passport', 'license', 'national_id', 'tax_id',
  'hash', 'cve', 'api_key', 'jwt', 'uuid', 'file_path', 'registry',
  'imei', 'imsi', 'serial', 'barcode', 'qr',
  'document', 'package', 'security', 'date', 'country', 'identifier',
  'image', 'keyword', 'unknown',
];

const FALLBACK = { label: 'Entity', ...C.gray, icon: LuTag, sf: 'tag' };

export function canonicalEntityType(type) {
  const t = String(type || '').trim().toLowerCase().replace(/[\s-]+/g, '_');
  return ENTITY_TYPE_ALIASES[t] || t;
}

/** The one corner radius of every entity tag on the web client, shared with
 * the service cards of the run view's Services section so the two read as one
 * family: rounded squares, never full pills. iOS: `Radius.tag`. */
export const TAG_RADIUS = 'rounded-lg';

/** { label, color, dot, icon, sf, known } for any type string. */
export function entityVisual(type) {
  const d = DEFS[canonicalEntityType(type)];
  if (!d) return { ...FALLBACK, symbol: FALLBACK.sf, label: type || 'Entity', known: false };
  const [label, pal, icon, sf] = d;
  // `symbol` = `sf` (the name iOS ScreenKit and EntityTypeChip docs use).
  return { label, color: pal.color, dot: pal.dot, icon, sf, symbol: sf, known: true };
}

/** Canonical types that have their own entry (tests and pickers). */
export const ENTITY_TYPES = Object.keys(DEFS);
