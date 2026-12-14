#!/usr/bin/env python3
"""Compare two `japanosint --list-pivots` outputs: what changed in the labels.

    python3 tools/diff_pivot_labels.py OLD.tsv NEW.tsv [--allow ID,...] [--summary]
    python3 tools/diff_pivot_labels.py --self-test

WHY. Entity types have ONE vocabulary since 2026-12-13 (docs/rules/
entity-types.md): the router's label (core/route_types.c, column
`route_types`) and the card's coarse mask derived from it (column
`entity_types`). A name added to the parameter table, an accepts declaration
or a hand-table row moves labels on many rows at once, and a label that
silently changed is a pivot offered for, or refused, a type it was not
before. This prints every difference in either column so each is reviewed:

    NEW      the row had no label in OLD (or was not a pivot) and has one now
    CHANGED  the row had a label and now has a different one
    REMOVED  the row had a label and has none now (or is no longer a pivot)

Exit status: 1 when any CHANGED or REMOVED row is not named in --allow (a
justification belongs in the commit message, one line per id), else 0. NEW
labels never fail the run: review them with the row's url (printed), `*`
labels may be sampled. --summary adds counts by type.

Columns (header row required): id, collector, engine, entity_types,
provenance, want, key_env, method, url, route_types, route_sample — the card
column is the 4th, the router column the 10th. Reads only the files given.
"""
import collections
import sys

CARD, ROUTER = 'entity_types', 'route_types'


def load(path):
    """id -> row dict, from a --list-pivots TSV."""
    rows = {}
    with open(path, encoding='utf-8', errors='replace') as f:
        header = f.readline().rstrip('\n').split('\t')
        for need in ('id', CARD, ROUTER):
            if need not in header:
                raise SystemExit('%s: no %r column (not --list-pivots output?)' % (path, need))
        for line in f:
            line = line.rstrip('\n')
            if not line:
                continue
            cells = line.split('\t')
            cells += [''] * (len(header) - len(cells))
            row = dict(zip(header, cells))
            rows[row['id']] = row
    return rows


def label_set(col, value):
    """A label as a comparable value: the card's list is a set; the router's
    keeps its primary|accepted split."""
    if col == CARD:
        return frozenset(x for x in value.split(',') if x)
    prim, _, acc = value.partition('|')
    return (frozenset(x for x in prim.split(',') if x),
            frozenset(x for x in acc.split(',') if x))


def compare(old, new):
    """[(verdict, column, id, old_value, new_value, url)]"""
    out = []
    for col in (CARD, ROUTER):
        for rid in sorted(set(old) | set(new)):
            o = old.get(rid, {}).get(col, '')
            n = new.get(rid, {}).get(col, '')
            url = (new.get(rid) or old.get(rid) or {}).get('url', '')
            if label_set(col, o) == label_set(col, n):
                continue
            if not o:
                verdict = 'NEW'
            elif not n:
                verdict = 'REMOVED'
            else:
                verdict = 'CHANGED'
            out.append((verdict, col, rid, o, n, url))
    return out


def type_deltas(diffs, col):
    """{type: [gained, lost]} over the card or router column."""
    acc = collections.defaultdict(lambda: [0, 0])
    for verdict, c, _rid, o, n, _url in diffs:
        if c != col:
            continue
        def words(v):
            return set(w for w in v.replace('|', ',').split(',') if w)
        for w in words(n) - words(o):
            acc[w][0] += 1
        for w in words(o) - words(n):
            acc[w][1] += 1
    return acc


def run(old_path, new_path, allow, summary, out=sys.stdout):
    old, new = load(old_path), load(new_path)
    diffs = compare(old, new)
    bad = 0
    for verdict, col, rid, o, n, url in diffs:
        mark = ''
        if verdict != 'NEW':
            if rid in allow:
                mark = ' (allowed)'
            else:
                bad += 1
        out.write('%s\t%s\t%s\t%s\t->\t%s\t%s%s\n' % (verdict, col, rid, o or '-', n or '-',
                                                      url, mark))
    counts = collections.Counter((d[0], d[1]) for d in diffs)
    for col in (CARD, ROUTER):
        out.write('# %s: NEW %d, CHANGED %d, REMOVED %d\n' % (
            col, counts[('NEW', col)], counts[('CHANGED', col)], counts[('REMOVED', col)]))
    if summary:
        for col in (CARD, ROUTER):
            for t, (g, l) in sorted(type_deltas(diffs, col).items()):
                out.write('# %s %s: +%d -%d\n' % (col, t, g, l))
    out.write('# pivots: %d old, %d new; %d unexplained CHANGED/REMOVED\n' % (
        len(old), len(new), bad))
    return 1 if bad else 0


def self_test():
    import io
    import os
    import tempfile
    hdr = ('id\tcollector\tengine\tentity_types\tprovenance\twant\tkey_env\tmethod\turl'
           '\troute_types\troute_sample\n')

    def row(i, card, router, url='https://x/'):
        return '%s\tosint\thp\t%s\t\t-\t-\tGET\t%s\t%s\t\n' % (i, card, url, router)

    old = hdr + row('A', 'domain_ip', 'ip') + row('B', '', '') + row('C', 'person', '|person') \
        + row('D', 'text', '*') + row('E', 'company,person', 'company|person')
    new = hdr + row('A', 'domain_ip', 'ip') + row('B', 'company', '|tax_id') \
        + row('C', 'person,company', '|person,company') + row('E', 'person,company', 'company|person') \
        + row('F', 'text', '|*')
    d = tempfile.mkdtemp()
    po, pn = os.path.join(d, 'old.tsv'), os.path.join(d, 'new.tsv')
    with open(po, 'w', encoding='utf-8') as f:
        f.write(old)
    with open(pn, 'w', encoding='utf-8') as f:
        f.write(new)
    got = compare(load(po), load(pn))
    want = {('NEW', CARD, 'B'), ('NEW', ROUTER, 'B'), ('CHANGED', CARD, 'C'),
            ('CHANGED', ROUTER, 'C'), ('REMOVED', CARD, 'D'), ('REMOVED', ROUTER, 'D'),
            ('NEW', CARD, 'F'), ('NEW', ROUTER, 'F')}
    have = set((v, c, i) for v, c, i, *_ in got)
    assert have == want, 'compare: %r' % (have ^ want)
    # E reorders the card list only: no difference. A keeps its label.
    buf = io.StringIO()
    assert run(po, pn, set(), True, buf) == 1, 'CHANGED/REMOVED must fail'
    assert '# entity_types: NEW 2, CHANGED 1, REMOVED 1' in buf.getvalue(), buf.getvalue()
    buf = io.StringIO()
    assert run(po, pn, {'C', 'D'}, False, buf) == 0, 'allowed ids must pass'
    assert '(allowed)' in buf.getvalue()
    # NEW alone never fails
    buf = io.StringIO()
    assert run(po, po, set(), False, buf) == 0
    # primary|accepted is a real difference for the router column
    assert label_set(ROUTER, 'ip|domain') != label_set(ROUTER, 'ip,domain')
    for p in (po, pn):
        os.unlink(p)
    os.rmdir(d)
    print('diff_pivot_labels self-test: ok')
    return 0


def main(argv):
    if '--self-test' in argv:
        return self_test()
    args, allow, summary = [], set(), False
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == '--allow':
            i += 1
            if i >= len(argv):
                raise SystemExit('--allow needs ID,...')
            allow |= set(x for x in argv[i].split(',') if x)
        elif a.startswith('--allow='):
            allow |= set(x for x in a[len('--allow='):].split(',') if x)
        elif a == '--summary':
            summary = True
        else:
            args.append(a)
        i += 1
    if len(args) != 2:
        sys.stderr.write(__doc__)
        return 2
    return run(args[0], args[1], allow, summary)


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
