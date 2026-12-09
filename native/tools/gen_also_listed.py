#!/usr/bin/env python3
"""Generate core/also_listed.def: the SECONDARY listings of open-data rows whose publisher's own labels
name more than one subject (RA-14 follow-up, 2026-12-06).

A source has exactly one collector (source_def.collector): its HOME. Runs, counts and stats never double.
Pass 3 (tools/od_publisher_tags.py) left a row unplaced when its publisher's tags and category named more
than one subject. This tool lists such a row ALSO under each subject collector its labels name, with the
label that says why (`publisher tag: covid19`, `publisher category: Sante / Social`), so a page for that
subject can show the row in a separate "also listed here" list. Nothing here moves a row.

  gen_also_listed.py            write core/also_listed.def
  gen_also_listed.py --check    exit 1 if the file on disk is stale (no write)
  gen_also_listed.py --stats    counts by note and subject (for the notes file)

Input: docs/audit-2026-11-14/reaudit-2026-12-02/opendata-publisher-tags.tsv (pass 3 evidence). In scope are
the rows whose note is tags-disagree, mixed-category-one-tag, tag-vs-category, tax-tag, tag-vs-title. For
each: the subjects named by the served category (pass 2's PUB_RULES / PUB_NEVER, as od_publisher_tags.cat_hits
applies them) UNION the subjects named by its tags (od_publisher_tags.tag_subject). The mapping is IMPORTED,
not copied. A row whose union is one subject or none is out of scope. A subject maps to the collector key
`<table>_<subject>` (how pass 3 placed a row: od_publisher_tags.cmd_plan); a subject that is not an
open-data subject (budget_tax) or whose key is not in collectors.def is not listed. The row's own collector
is never an also-listing.
"""
import sys, os, re, collections
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import split_beats_by_theme as sb
import od_publisher_categories as pc
import od_publisher_tags as pt

NATIVE = os.path.dirname(HERE)
OUT = os.path.join(NATIVE, 'core', 'also_listed.def')
DEF = os.path.join(NATIVE, 'core', 'collectors.def')
IN_SCOPE = ('tags-disagree', 'mixed-category-one-tag', 'tag-vs-category', 'tax-tag', 'tag-vs-title')

# Mappings dropped from the listings because the accuracy read (docs/audit-2026-11-14/reaudit-2026-12-02/
# also-listed.md) found them clearly wrong: (subject, regex over the FOLDED label text, reason).
EXCLUDED = [
    ('education', re.compile(r'schulden'),
     'tag "Schulden" means debts; the shared tag rule matches the stem "schul" (school) and listed a debt-enforcement table under education'),
    ('budget', re.compile(r'^economia e finanze$'),
     'category "Economia e finanze" is a whole-portal bucket; read as budget it listed tourist-arrival tables (2 of 2 wrong in the sample); its economy reading is kept'),
    ('budget', re.compile(r'^office of citywide procurement$'),
     'tag names a New York City office (DCAS), not a subject: all 6 listings were civil-service lists (read 2026-12-07)'),
    ('economy', re.compile(r'persona$'),
     'tags such as "Industrial & Commercial Persona" name an AUDIENCE of an electricity-network table, not a subject (2 of 3 wrong in the sample)'),
]


# One ROW under one subject, where the mapping is right elsewhere: tag "accident"
# -> safety is right on 22 of 23 rows (California crash-record tables) and wrong
# on this one.
# Collector families whose rows get NO secondary listing. batch 74 (Socrata): the generator's output over its rows was
# read by hand on 2026-12-07 at three tightenings (60 listings each): about 70% right and 10-13% clearly wrong (a
# comptroller-reports table listed under health and police, an illegal-dumping table under health, a street-condition
# table under housing, culture from the broad category "Comercio, Industria y Turismo"), against 73% right / 3% wrong
# for the earlier tables. Their labels name the portal's buckets more than the dataset, so nothing is listed until a
# rule that clears the earlier bar is found; the rows keep their one home collector.
NOT_LISTED_BASES = {'hp3b74_socrata'}

EXCLUDED_ROWS = {
    ('JO67_SOCRATA_FD66AA468D', 'safety'):
        'Texas insurance complaints: tag "accident" is a complaint category, not road or public safety (read 2026-12-07)',
}


def excluded(subject, folded):
    return any(s == subject and rx.search(folded) for s, rx, _why in EXCLUDED)


def esc(s):
    return s.replace('\\', '\\\\').replace('"', '\\"')


def labels(cat, tags_s):
    """-> {subject: [basis, ...]} from the served category and tags."""
    out = collections.OrderedDict()
    for t in [t.strip() for t in re.split(r';|\|', cat or '') if t.strip()]:
        f = sb.od_fold(t)
        if pc.PUB_NEVER.search(f):
            continue
        for subj, rx in pc.PUB_RULES:
            if rx.search(f) and not excluded(subj, f):
                out.setdefault(subj, [])
                b = 'publisher category: ' + t
                if b not in out[subj]:
                    out[subj].append(b)
    for t in [t.strip() for t in re.split(r';\s*', tags_s or '') if t.strip()]:
        subj = pt.tag_subject(t)
        if subj and not excluded(subj, sb.od_fold(t)):
            out.setdefault(subj, [])
            b = 'publisher tag: ' + t
            if b not in out[subj]:
                out[subj].append(b)
    return out


def build():
    keys = set(re.findall(r'^COLLECTOR\("([^"]+)"', open(DEF, encoding='utf-8').read(), re.M))
    rows = {r['id']: r for r in sb.od_rows()}
    home = {k: (r['collector'] or r['base']) for k, r in rows.items()}
    lines, st = set(), collections.Counter()
    for l in open(pt.EVID3, encoding='utf-8'):
        if l.startswith('#') or l.startswith('id\t'):
            continue
        f = l.rstrip('\n').split('\t')
        if len(f) < 10 or f[8] not in IN_SCOPE:
            continue
        sid, table, cat, tags = f[0], f[1], f[4], f[5]
        st['in_scope'] += 1
        st['note:' + f[8]] += 1
        if sid not in home:
            st['row-not-in-tree'] += 1
            continue
        if rows[sid]['base'] in NOT_LISTED_BASES:
            st['not-listed-family'] += 1
            continue
        lab = labels(cat, tags)
        lab = {s: b for s, b in lab.items() if s in sb.OD_SUBJECTS}
        if len(lab) < 2:
            st['out_of_scope_single_or_empty'] += 1
            continue
        n = 0
        for subj, bases in lab.items():
            if (sid, subj) in EXCLUDED_ROWS:
                st['excluded-row'] += 1
                continue
            key = rows[sid]['base'] + '_' + subj
            if key not in keys:
                st['no-collector:' + key] += 1
                continue
            if key == home[sid]:
                st['is-home'] += 1
                continue
            for b in bases:
                lines.add((sid, key, b))
                st['subject:' + subj] += 1
                n += 1
        st['listed_rows' if n else 'no-listing-row'] += 1
    return sorted(lines), st


HEAD = ('/* core/also_listed.def -- GENERATED by tools/gen_also_listed.py from the pass 3 evidence\n'
        ' * (docs/audit-2026-11-14/reaudit-2026-12-02/opendata-publisher-tags.tsv). Do not edit; run `make also-listed`.\n'
        ' *\n'
        ' * A SECONDARY listing: the open-data row `id` is also listed under collector `key` because its publisher\'s\n'
        ' * own labels name that subject as well as another. `basis` says which label. The row\'s home collector\n'
        ' * (source_def.collector) is unchanged and never appears here; runs and counts are never doubled.\n'
        ' *\n'
        ' *   ALSO_LISTED(source_id, collector_key, basis)\n'
        ' */\n')


def render(lines):
    return HEAD + ''.join('ALSO_LISTED("%s", "%s", "%s")\n' % (esc(a), esc(b), esc(c)) for a, b, c in lines)


if __name__ == '__main__':
    lines, st = build()
    txt = render(lines)
    a = sys.argv[1:]
    if a[:1] == ['--check']:
        cur = open(OUT, encoding='utf-8').read() if os.path.exists(OUT) else ''
        if cur != txt:
            print('also-listed-check: core/also_listed.def is stale; run `make also-listed`', file=sys.stderr)
            sys.exit(1)
        print('also-listed-check: core/also_listed.def is current (%d listings)' % len(lines))
    elif a[:1] == ['--sample']:      # --sample N SEED: N random listings with the row's title, for the hand read
        import random
        names = {r['id']: r['name'] for r in sb.od_rows()}
        L = list(lines)
        random.Random(int(a[2])).shuffle(L)
        for i, (sid, key, b) in enumerate(L[:int(a[1])]):
            print('\t'.join([str(i), sid, key, b[:70], names[sid][:100]]))
    elif a[:1] == ['--stats']:
        for k, v in sorted(st.items()):
            print(f'{k}\t{v}')
        print('listings\t%d' % len(lines))
    else:
        open(OUT, 'w', encoding='utf-8').write(txt)
        print('wrote %s: %d listings' % (OUT, len(lines)))
