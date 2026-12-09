// Single source of truth for entity-type rendering (chips, highlighter,
// graph, profile). Mirrors the OSINTsaas EntityReviewPanel colour/icon maps,
// reskinned to JapanOSINT Tailwind tokens. Covers the 45-type taxonomy from
// the analysis grammar; unknown types fall back to a neutral style.
//
// `icon` is the web glyph (lucide); `symbol` is the SF Symbol the iOS app
// uses for the same type (ios/JapanOsintApp/Shared/ScreenKit.swift, `EntityStyle`), so a
// type looks the same on both. Chip colours carry a `light:` variant: the
// 300-weight text that reads on carbon is illegible on white.
import {
  LuMail, LuServer, LuGlobe, LuLink, LuNetwork, LuPhone, LuAtSign, LuUser,
  LuBuilding2, LuMapPin, LuCrosshair, LuCar, LuPlane, LuShip, LuContainer,
  LuBitcoin, LuHash, LuShieldAlert, LuTag, LuCircleDot,
} from 'react-icons/lu';

const chip = (c) => `bg-${c}-500/15 text-${c}-300 border-${c}-500/30 light:text-${c}-700 light:bg-${c}-500/10`;

// Tailwind only generates classes it can see literally, so the computed
// strings above are spelled out once here for the content scanner:
// bg-blue-500/15 text-blue-300 border-blue-500/30 light:text-blue-700 light:bg-blue-500/10
// bg-green-500/15 text-green-300 border-green-500/30 light:text-green-700 light:bg-green-500/10
// bg-purple-500/15 text-purple-300 border-purple-500/30 light:text-purple-700 light:bg-purple-500/10
// bg-yellow-500/15 text-yellow-300 border-yellow-500/30 light:text-yellow-700 light:bg-yellow-500/10
// bg-pink-500/15 text-pink-300 border-pink-500/30 light:text-pink-700 light:bg-pink-500/10
// bg-indigo-500/15 text-indigo-300 border-indigo-500/30 light:text-indigo-700 light:bg-indigo-500/10
// bg-orange-500/15 text-orange-300 border-orange-500/30 light:text-orange-700 light:bg-orange-500/10
// bg-rose-500/15 text-rose-300 border-rose-500/30 light:text-rose-700 light:bg-rose-500/10
// bg-amber-500/15 text-amber-300 border-amber-500/30 light:text-amber-700 light:bg-amber-500/10
// bg-sky-500/15 text-sky-300 border-sky-500/30 light:text-sky-700 light:bg-sky-500/10
// bg-cyan-500/15 text-cyan-300 border-cyan-500/30 light:text-cyan-700 light:bg-cyan-500/10
// bg-emerald-500/15 text-emerald-300 border-emerald-500/30 light:text-emerald-700 light:bg-emerald-500/10
// bg-teal-500/15 text-teal-300 border-teal-500/30 light:text-teal-700 light:bg-teal-500/10
// bg-slate-500/15 text-slate-300 border-slate-500/30 light:text-slate-700 light:bg-slate-500/10
// bg-red-500/15 text-red-300 border-red-500/30 light:text-red-700 light:bg-red-500/10
// bg-gray-500/15 text-gray-300 border-gray-500/30 light:text-gray-700 light:bg-gray-500/10

const MAP = {
  email:    { color: chip('blue'), dot: '#60a5fa', label: 'Email', icon: LuMail, symbol: 'envelope' },
  ip:       { color: chip('green'), dot: '#4ade80', label: 'IP', icon: LuServer, symbol: 'server.rack' },
  domain:   { color: chip('purple'), dot: '#c084fc', label: 'Domain', icon: LuGlobe, symbol: 'globe' },
  url:      { color: chip('purple'), dot: '#c084fc', label: 'URL', icon: LuLink, symbol: 'link' },
  dns:      { color: chip('purple'), dot: '#c084fc', label: 'DNS', icon: LuNetwork, symbol: 'network' },
  phone:    { color: chip('yellow'), dot: '#facc15', label: 'Phone', icon: LuPhone, symbol: 'phone' },
  username: { color: chip('pink'), dot: '#f472b6', label: 'Username', icon: LuAtSign, symbol: 'at' },
  person:   { color: chip('indigo'), dot: '#818cf8', label: 'Person', icon: LuUser, symbol: 'person' },
  company:  { color: chip('orange'), dot: '#fb923c', label: 'Company', icon: LuBuilding2, symbol: 'building.2' },
  address:  { color: chip('rose'), dot: '#fb7185', label: 'Address', icon: LuMapPin, symbol: 'mappin.and.ellipse' },
  coordinates: { color: chip('rose'), dot: '#fb7185', label: 'Coords', icon: LuCrosshair, symbol: 'scope' },
  vehicle:  { color: chip('amber'), dot: '#fbbf24', label: 'Vehicle', icon: LuCar, symbol: 'car' },
  flight:   { color: chip('sky'), dot: '#38bdf8', label: 'Flight', icon: LuPlane, symbol: 'airplane' },
  vessel:   { color: chip('cyan'), dot: '#22d3ee', label: 'Vessel', icon: LuShip, symbol: 'ferry' },
  container:{ color: chip('cyan'), dot: '#22d3ee', label: 'Container', icon: LuContainer, symbol: 'shippingbox' },
  crypto:   { color: chip('emerald'), dot: '#34d399', label: 'Crypto', icon: LuBitcoin, symbol: 'bitcoinsign.circle' },
  asn:      { color: chip('teal'), dot: '#2dd4bf', label: 'ASN', icon: LuNetwork, symbol: 'point.3.connected.trianglepath.dotted' },
  hash:     { color: chip('slate'), dot: '#94a3b8', label: 'Hash', icon: LuHash, symbol: 'number' },
  cve:      { color: chip('red'), dot: '#f87171', label: 'CVE', icon: LuShieldAlert, symbol: 'exclamationmark.shield' },
  keyword:  { color: chip('gray'), dot: '#9ca3af', label: 'Keyword', icon: LuTag, symbol: 'tag' },
};
const FALLBACK = { color: chip('gray'), dot: '#9ca3af', label: 'Entity', icon: LuCircleDot, symbol: 'circle.dashed' };

export function entityVisual(type) {
  return MAP[String(type || '').toLowerCase()] || { ...FALLBACK, label: type || 'Entity' };
}
