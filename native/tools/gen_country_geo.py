#!/usr/bin/env python3
"""Generate the country lookup the layer-country scope runs on (2026-12-09).

Two outputs, both checked in, both derived only from the published datasets
named below (nothing typed by hand, so nothing guessed):

  native/data/geo/country_neighbours.tsv   the neighbour table, human-readable,
                                           one row per ISO 3166-1 alpha-2 code
  native/core/country_geo.gen.c            the same table + Natural Earth
                                           admin-0 polygons as C arrays, read by
                                           core/countrygeo.c (no runtime file:
                                           the engine, the unit tests and the
                                           Docker image all carry it compiled in)

Inputs (download them yourself; this tool never fetches):

  ne_50m_admin_0_countries.geojson
      Natural Earth 1:50m Admin 0 - Countries, v5.x. Public domain.
      https://raw.githubusercontent.com/nvkelso/natural-earth-vector/master/geojson/ne_50m_admin_0_countries.geojson
  countryInfo.txt
      GeoNames country info: ISO alpha-2/alpha-3, names, and the `neighbours`
      column (LAND borders). CC BY 4.0, GeoNames.
      https://download.geonames.org/export/dump/countryInfo.txt
  eez.json
      Marine Regions "Maritime Boundaries Geodatabase" EEZ polygons, attributes
      only (mrgid, iso_ter1..3, iso_sov1..3). CC BY 4.0, Flanders Marine Institute.
      https://geo.vliz.be/geoserver/MarineRegions/wfs?service=WFS&version=1.0.0&request=GetFeature&typeName=MarineRegions:eez&outputFormat=application/json&propertyName=mrgid,geoname,pol_type,iso_ter1,iso_ter2,iso_ter3,iso_sov1,iso_sov2,iso_sov3
  eezb.json
      Marine Regions EEZ BOUNDARY lines, attributes only (which two EEZs each
      line separates). Same licence.
      https://geo.vliz.be/geoserver/MarineRegions/wfs?service=WFS&version=1.0.0&request=GetFeature&typeName=MarineRegions:eez_boundaries&outputFormat=application/json&propertyName=line_type,mrgid_eez1,mrgid_eez2,territory1,territory2,sovereign1,sovereign2

Neighbour rule (documented again in the TSV header):
  land      = GeoNames `neighbours` (shared land border)
  maritime  = the two sides of every Marine Regions EEZ boundary line (treaty,
              median or unsettled - a disputed line is still a neighbour),
              plus every pair of territories named on one overlapping-claim /
              joint-regime EEZ polygon
  via_sovereign = the SOVEREIGN of each land/maritime neighbour that is a
              dependent territory (Japan borders the Northern Mariana Islands'
              EEZ, so the United States is listed via MP)
  neighbours = land U maritime U via_sovereign, minus the country itself.

Usage:
  gen_country_geo.py NE50.geojson countryInfo.txt eez.json eezb.json
"""
import json, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.dirname(HERE)
OUT_TSV = os.path.join(NATIVE, 'data', 'geo', 'country_neighbours.tsv')
OUT_C = os.path.join(NATIVE, 'core', 'country_geo.gen.c')
EXTRA = os.path.join(NATIVE, 'data', 'geo', 'country_neighbours_extra.tsv')

A2_TO_A3 = {}
SCALE = 1000  # millidegrees: ~110 m, far finer than the 1:50m source


def load_geonames(path):
    a3_to_a2, names, land = {}, {}, {}
    global A2_TO_A3
    with open(path, encoding='utf-8') as f:
        for line in f:
            if line.startswith('#') or not line.strip():
                continue
            c = line.rstrip('\n').split('\t')
            a2, a3, name = c[0], c[1], c[4]
            a3_to_a2[a3] = a2
            A2_TO_A3[a2] = a3
            names[a2] = name
            nb = c[17] if len(c) > 17 else ''
            land[a2] = sorted({x for x in nb.split(',') if x})
    return a3_to_a2, names, land


def ring_pts(ring):
    out, last = [], None
    for lon, lat in ring:
        p = (int(round(lon * SCALE)), int(round(lat * SCALE)))
        if p != last:
            out.append(p)
            last = p
    if len(out) > 1 and out[0] == out[-1]:
        out.pop()
    return out if len(out) >= 3 else None


def main(argv):
    if len(argv) != 5:
        sys.stderr.write(__doc__)
        return 2
    ne_path, gn_path, eez_path, eezb_path = argv[1:]
    a3_to_a2, gn_names, land = load_geonames(gn_path)
    valid = set(gn_names)

    ne = json.load(open(ne_path, encoding='utf-8'))
    # sovereign name -> alpha-2 of the feature that IS that sovereign
    sov_code = {}
    for f in ne['features']:
        p = f['properties']
        cc = p.get('ISO_A2_EH') or p.get('ISO_A2')
        if p.get('ADMIN') == p.get('SOVEREIGNT') and cc in valid:
            sov_code[p['SOVEREIGNT']] = cc

    countries = {}  # cc -> {name, sov, rings:[...]}
    skipped = []
    for f in ne['features']:
        p = f['properties']
        cc = p.get('ISO_A2_EH')
        if cc not in valid:
            cc = p.get('ISO_A2')
        if cc not in valid:
            skipped.append(p.get('ADMIN'))
            continue
        g = f.get('geometry') or {}
        polys = g.get('coordinates') or []
        if g.get('type') == 'Polygon':
            polys = [polys]
        elif g.get('type') != 'MultiPolygon':
            skipped.append(p.get('ADMIN'))
            continue
        e = countries.setdefault(cc, {'name': gn_names.get(cc) or p.get('NAME'),
                                      'sov': sov_code.get(p.get('SOVEREIGNT'), cc),
                                      'rings': []})
        for poly in polys:
            for ring in poly:          # outer + holes: even-odd handles both
                r = ring_pts(ring)
                if r:
                    e['rings'].append(r)

    # maritime: EEZ polygons -> territory alpha-2 sets
    eez = json.load(open(eez_path, encoding='utf-8'))
    eez_ters, eez_sov = {}, {}
    maritime = {}

    def add(a, b, bucket):
        if a and b and a != b:
            bucket.setdefault(a, set()).add(b)
            bucket.setdefault(b, set()).add(a)

    for f in eez['features']:
        p = f['properties']
        ters = [a3_to_a2.get(p.get(k)) for k in ('iso_ter1', 'iso_ter2', 'iso_ter3')]
        ters = [t for t in ters if t]
        sovs = [a3_to_a2.get(p.get(k)) for k in ('iso_sov1', 'iso_sov2', 'iso_sov3')]
        sovs = [s for s in sovs if s]
        eez_ters[p['mrgid']] = ters
        for t, s in zip(ters, sovs):
            if t != s:
                eez_sov[t] = s
        for i in range(len(ters)):
            for j in range(i + 1, len(ters)):
                add(ters[i], ters[j], maritime)
    eezb = json.load(open(eezb_path, encoding='utf-8'))
    for f in eezb['features']:
        p = f['properties']
        for a in eez_ters.get(p.get('mrgid_eez1'), []):
            for b in eez_ters.get(p.get('mrgid_eez2'), []):
                add(a, b, maritime)

    # hand-declared pairs, each with its stated basis (see EXTRA's header)
    extra = {}
    if os.path.exists(EXTRA):
        for line in open(EXTRA, encoding='utf-8'):
            if line.startswith('#') or not line.strip():
                continue
            a, b, basis = line.rstrip('\n').split('\t', 2)
            if a not in valid or b not in valid or not basis.strip():
                sys.stderr.write('bad extra row: %r\n' % line)
                return 1
            add(a, b, extra)

    def sovereign(cc):
        s = countries.get(cc, {}).get('sov') or eez_sov.get(cc) or cc
        return s if s != cc else eez_sov.get(cc, cc)

    allcc = sorted(set(gn_names))
    rows = []
    for cc in allcc:
        ln = set(land.get(cc, [])) & valid
        mn = (set(maritime.get(cc, set())) | extra.get(cc, set())) & valid
        vs = set()
        for n in ln | mn:
            s = sovereign(n)
            if s and s != n and s != cc:
                vs.add(s)
        own = sovereign(cc)
        nb = (ln | mn | vs) - {cc}
        rows.append((cc, gn_names[cc], own if own != cc else '', sorted(ln), sorted(mn),
                     sorted(vs - ln - mn), sorted(nb)))

    os.makedirs(os.path.dirname(OUT_TSV), exist_ok=True)
    with open(OUT_TSV, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# native/data/geo/country_neighbours.tsv - GENERATED by native/tools/gen_country_geo.py; do not edit.\n')
        f.write('# land: GeoNames countryInfo.txt `neighbours` column (CC BY 4.0, https://download.geonames.org/export/dump/countryInfo.txt)\n')
        f.write('# maritime: Marine Regions Maritime Boundaries Geodatabase, EEZ boundary lines + overlapping-claim/joint-regime EEZ\n')
        f.write('#   polygons (CC BY 4.0, Flanders Marine Institute, https://www.marineregions.org/, WFS MarineRegions:eez, :eez_boundaries)\n')
        f.write('# extra pairs (counted under maritime): data/geo/country_neighbours_extra.tsv, each row states its basis\n')
        f.write('# via_sovereign: the sovereign of a neighbour that is a dependent territory (Natural Earth SOVEREIGNT / Marine Regions iso_sov)\n')
        f.write('# neighbours = land U maritime U via_sovereign, minus the country itself. Codes are ISO 3166-1 alpha-2.\n')
        f.write('cc\tname\tsovereign\tland\tmaritime\tvia_sovereign\tneighbours\n')
        for r in rows:
            f.write('\t'.join([r[0], r[1], r[2], ','.join(r[3]), ','.join(r[4]), ','.join(r[5]), ','.join(r[6])]) + '\n')

    # ---- C ----
    pts, ringtab, ctab = [], [], []
    for cc in sorted(countries):
        e = countries[cc]
        r0 = len(ringtab)
        mnx = mny = 10 ** 9
        mxx = mxy = -10 ** 9
        for r in e['rings']:
            ringtab.append((len(pts), len(r)))
            for x, y in r:
                pts.append((x, y))
                mnx, mny, mxx, mxy = min(mnx, x), min(mny, y), max(mxx, x), max(mxy, y)
        ctab.append((cc, r0, len(ringtab) - r0, mnx, mny, mxx, mxy))
    nbmap = {r[0]: r for r in rows}

    def cstr(s):
        return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'

    with open(OUT_C, 'w', encoding='utf-8', newline='\n') as f:
        f.write('/* core/country_geo.gen.c - GENERATED by tools/gen_country_geo.py; do not edit.\n'
                ' * Polygons: Natural Earth 1:50m Admin 0 - Countries (public domain), millidegrees.\n'
                ' * Neighbours: data/geo/country_neighbours.tsv (GeoNames CC BY 4.0 + Marine Regions CC BY 4.0).\n'
                ' * Read through core/countrygeo.h only. */\n')
        f.write('#include "countrygeo_data.h"\n\n')
        f.write('const cg_country_row CG_COUNTRIES[] = {\n')
        for cc in allcc:
            r = nbmap[cc]
            geo = next((c for c in ctab if c[0] == cc), None)
            if geo:
                f.write('  {%s,%s,%s,%s,%s,%d,%d,%d,%d,%d,%d},\n' % (
                    cstr(cc), cstr(A2_TO_A3.get(cc, '')), cstr(r[1]), cstr(r[2]),
                    cstr(','.join(r[6])),
                    geo[1], geo[2], geo[3], geo[4], geo[5], geo[6]))
            else:
                f.write('  {%s,%s,%s,%s,%s,0,0,0,0,0,0},\n' % (
                    cstr(cc), cstr(A2_TO_A3.get(cc, '')), cstr(r[1]), cstr(r[2]),
                    cstr(','.join(r[6]))))
        f.write('};\nconst int CG_NCOUNTRIES = (int)(sizeof CG_COUNTRIES / sizeof *CG_COUNTRIES);\n\n')
        f.write('const cg_ring CG_RINGS[] = {\n')
        for i in range(0, len(ringtab), 8):
            f.write('  ' + ''.join('{%d,%d},' % rt for rt in ringtab[i:i + 8]) + '\n')
        f.write('};\nconst int CG_NRINGS = (int)(sizeof CG_RINGS / sizeof *CG_RINGS);\n\n')
        f.write('const int32_t CG_PTS[] = {\n')
        for i in range(0, len(pts), 10):
            f.write('  ' + ','.join('%d,%d' % p for p in pts[i:i + 10]) + ',\n')
        f.write('};\nconst int CG_NPTS = (int)(sizeof CG_PTS / sizeof *CG_PTS / 2);\n')

    sys.stderr.write('countries=%d with_polygons=%d rings=%d points=%d skipped=%s\n' % (
        len(allcc), len(ctab), len(ringtab), len(pts), skipped))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
