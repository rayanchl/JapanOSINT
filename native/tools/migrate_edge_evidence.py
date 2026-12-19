#!/usr/bin/env python3
"""Give every pre-evidence graph edge its evidence row, then derive its weight.

WHY THIS EXISTS (core/entitystore.c, "edge weight: noisy-OR over distinct
evidence", 2026-12-12)
An edge's weight in entity_relationships used to be a RUNNING SUM of every
write, and only the first write's evidence_uid was kept. Since 2026-12-12 each
write is a row in entity_edge_evidence (edge, evidence_uid, origin, weight in
0..1) and the edge's weight is derived from those rows:

    weight = 1 - PRODUCT over distinct origins (1 - max weight from that origin)

The engine converts an old edge lazily, the first time a new write (or a merge)
touches it (edge_seed_legacy in entitystore.c). This tool does the same for the
whole table at once, with the SAME seed SQL:

  seed     an edge with an evidence_uid and no evidence rows gets one row:
           evidence_uid and origin = the edge's evidence_uid, weight = the
           edge's stored weight when it is within 0..1 (one write is exactly
           that), NULL (unknown, counted in nothing) when the sum had passed 1
           and its terms cannot be recovered.
  derive   every edge with at least one evidence row of known weight has its
           weight set to the noisy-OR above. An edge with no known weight keeps
           its stored weight, as the engine does.

Nothing else is touched: no edge or evidence row is deleted, an edge without an
evidence_uid (refused by the engine since 2026-12-07) is left as it is and
counted.

USAGE (dry run is the default: it opens the database read-only and reports
what --apply would do)
  python3 native/tools/migrate_edge_evidence.py --db $JO_DB
  python3 native/tools/migrate_edge_evidence.py --db $JO_DB --apply
  python3 native/tools/migrate_edge_evidence.py --self-test

The live database (<repo>/data/japanmap.db, the binary's built-in default) is
refused unless --live-db is given as well: stop the server first, take a backup
(tools/db-backup.py), then run it.
"""

import argparse
import os
import sqlite3
import sys
import tempfile

# The DDL and seed SQL are copies of core/entitystore.c (EDGE_EV_DDL,
# edge_seed_legacy). Keep them identical.
EDGE_EV_DDL = (
    "CREATE TABLE IF NOT EXISTS entity_edge_evidence ("
    " src_entity_id TEXT NOT NULL REFERENCES entities(entity_id) ON DELETE CASCADE,"
    " dst_entity_id TEXT NOT NULL REFERENCES entities(entity_id) ON DELETE CASCADE,"
    " rel_type      TEXT NOT NULL,"
    " evidence_uid  TEXT NOT NULL,"
    " origin        TEXT NOT NULL,"
    " weight        REAL,"
    " first_seen_at TEXT NOT NULL DEFAULT (datetime('now')),"
    " last_seen_at  TEXT NOT NULL DEFAULT (datetime('now')),"
    " PRIMARY KEY (src_entity_id, dst_entity_id, rel_type, evidence_uid));"
    "CREATE INDEX IF NOT EXISTS idx_eee_dst"
    " ON entity_edge_evidence(dst_entity_id);"
)

SEED_SELECT = (
    " SELECT r.src_entity_id,r.dst_entity_id,r.rel_type,r.evidence_uid,"
    "  r.evidence_uid,"
    "  CASE WHEN r.weight>=0 AND r.weight<=1 THEN r.weight ELSE NULL END,"
    "  r.first_seen_at,r.last_seen_at"
    " FROM entity_relationships r WHERE (1)"
    "  AND r.evidence_uid IS NOT NULL AND r.evidence_uid<>''"
    "  AND NOT EXISTS (SELECT 1 FROM entity_edge_evidence e"
    "   WHERE e.src_entity_id=r.src_entity_id AND e.dst_entity_id=r.dst_entity_id"
    "     AND e.rel_type=r.rel_type)"
)

SEED_INSERT = (
    "INSERT OR IGNORE INTO entity_edge_evidence (src_entity_id,dst_entity_id,"
    "rel_type,evidence_uid,origin,weight,first_seen_at,last_seen_at)" + SEED_SELECT
)

# Without the evidence table (a database no new build has written to yet) the
# seed is every edge with an evidence_uid.
SEED_SELECT_NO_TABLE = (
    " SELECT r.src_entity_id,r.dst_entity_id,r.rel_type,r.evidence_uid,"
    "  r.evidence_uid,"
    "  CASE WHEN r.weight>=0 AND r.weight<=1 THEN r.weight ELSE NULL END,"
    "  r.first_seen_at,r.last_seen_at"
    " FROM entity_relationships r"
    " WHERE r.evidence_uid IS NOT NULL AND r.evidence_uid<>''"
)

EPS = 1e-12


def live_db_path():
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.normpath(os.path.join(here, "..", "..", "data", "japanmap.db"))


def is_live(path):
    live = live_db_path()
    try:
        if os.path.exists(live) and os.path.exists(path):
            return os.path.samefile(path, live)
    except OSError:
        pass
    return os.path.normcase(os.path.realpath(path)) == os.path.normcase(os.path.realpath(live))


def clamp(x):
    """es_noisy_or's clamp of one weight: NaN/None unknown, else into 0..1."""
    if x is None or x != x:
        return None
    return 0.0 if x < 0 else 1.0 if x > 1 else float(x)


def table_exists(con, name):
    return con.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name=?",
                       (name,)).fetchone() is not None


def derive(con, have_table):
    """Yield (src, dst, rel, stored_weight, derived_weight, known_origins) for
    every edge with at least one evidence row of known weight, counting the rows
    the seed would add (a no-op after --apply has seeded)."""
    seed = SEED_SELECT if have_table else SEED_SELECT_NO_TABLE
    parts = []
    if have_table:
        parts.append("SELECT src_entity_id s,dst_entity_id d,rel_type t,origin o,weight w"
                     " FROM entity_edge_evidence")
    parts.append("SELECT x1,x2,x3,x5,x6 FROM seed")
    sql = ("WITH seed(x1,x2,x3,x4,x5,x6,x7,x8) AS (" + seed + "),"
           " ev(s,d,t,o,w) AS (" + " UNION ALL ".join(parts) + ")"
           " SELECT ev.s,ev.d,ev.t,ev.o,MAX(ev.w),r.weight FROM ev"
           " JOIN entity_relationships r ON r.src_entity_id=ev.s"
           "  AND r.dst_entity_id=ev.d AND r.rel_type=ev.t"
           " WHERE ev.w IS NOT NULL GROUP BY ev.s,ev.d,ev.t,ev.o"
           " ORDER BY ev.s,ev.d,ev.t")
    cur = None
    q = 1.0
    known = 0
    stored = None
    for s, d, t, _o, w, rw in con.execute(sql):
        key = (s, d, t)
        if key != cur:
            if cur is not None:
                yield cur + (stored, 1.0 - q, known)
            cur, q, known, stored = key, 1.0, 0, rw
        c = clamp(w)
        if c is None:
            continue
        q *= 1.0 - c
        known += 1
    if cur is not None:
        yield cur + (stored, 1.0 - q, known)


def run(path, apply, out=sys.stdout):
    """Returns a dict of counts. Dry run opens read-only and writes nothing."""
    if apply:
        con = sqlite3.connect(path, isolation_level=None)
    else:
        con = sqlite3.connect("file:%s?mode=ro" % path.replace("?", "%3f"), uri=True,
                              isolation_level=None)
    try:
        if not table_exists(con, "entity_relationships"):
            raise SystemExit("%s: no entity_relationships table (not a JapanOSINT database?)" % path)
        st = {}
        st["edges"] = con.execute("SELECT COUNT(*) FROM entity_relationships").fetchone()[0]
        st["edges_without_evidence_uid"] = con.execute(
            "SELECT COUNT(*) FROM entity_relationships"
            " WHERE evidence_uid IS NULL OR evidence_uid=''").fetchone()[0]
        if apply:
            con.execute("BEGIN IMMEDIATE")
            for stmt in EDGE_EV_DDL.split(";"):
                if stmt.strip():
                    con.execute(stmt)
        have_table = table_exists(con, "entity_edge_evidence")
        seed = SEED_SELECT if have_table else SEED_SELECT_NO_TABLE
        st["seed_rows"] = con.execute("SELECT COUNT(*) FROM (" + seed + ")").fetchone()[0]
        st["seed_rows_unknown_weight"] = con.execute(
            "WITH q(a,b,c,d,e,f,g,h) AS (" + seed + ") SELECT COUNT(*) FROM q WHERE f IS NULL"
        ).fetchone()[0]
        if apply:
            cur = con.execute(SEED_INSERT)
            st["seeded"] = cur.rowcount
        derived = 0
        changes = []
        for s, d, t, stored, w, _known in derive(con, have_table or apply):
            derived += 1
            if stored is None or abs(stored - w) > EPS:
                changes.append((w, s, d, t))
        st["edges_derived"] = derived
        st["edges_weight_changed"] = len(changes)
        st["edges_left_unknown"] = st["edges"] - st["edges_without_evidence_uid"] - derived
        if apply:
            con.executemany("UPDATE entity_relationships SET weight=?1"
                            " WHERE src_entity_id=?2 AND dst_entity_id=?3 AND rel_type=?4",
                            changes)
            con.execute("COMMIT")
        st["sample"] = changes[:5]
    except BaseException:
        if apply and con.in_transaction:
            con.execute("ROLLBACK")
        raise
    finally:
        con.close()
    mode = "APPLIED" if apply else "dry run (nothing written; --apply to write)"
    print("migrate_edge_evidence: %s on %s" % (mode, path), file=out)
    print("  edges                       %d" % st["edges"], file=out)
    print("  without evidence_uid (left) %d" % st["edges_without_evidence_uid"], file=out)
    print("  evidence rows to seed       %d (%d of unknown weight: summed past 1)"
          % (st["seed_rows"], st["seed_rows_unknown_weight"]), file=out)
    print("  edges derived (noisy-OR)    %d" % st["edges_derived"], file=out)
    print("  of which weight changes     %d" % st["edges_weight_changed"], file=out)
    print("  no known weight (kept)      %d" % st["edges_left_unknown"], file=out)
    for w, s, d, t in st["sample"]:
        print("    %s -[%s]-> %s  => %.6f" % (s, t, d, w), file=out)
    return st


# ── self-test ───────────────────────────────────────────────────────────────

SCHEMA = """
CREATE TABLE entities (entity_id TEXT PRIMARY KEY);
CREATE TABLE entity_relationships (
  src_entity_id TEXT NOT NULL REFERENCES entities(entity_id) ON DELETE CASCADE,
  dst_entity_id TEXT NOT NULL REFERENCES entities(entity_id) ON DELETE CASCADE,
  rel_type      TEXT NOT NULL,
  weight        REAL NOT NULL DEFAULT 1.0,
  evidence_uid  TEXT,
  first_seen_at TEXT NOT NULL DEFAULT (datetime('now')),
  last_seen_at  TEXT NOT NULL DEFAULT (datetime('now')),
  PRIMARY KEY (src_entity_id, dst_entity_id, rel_type));
"""


def self_test():
    import io
    fails = []

    def check(cond, msg):
        if not cond:
            fails.append(msg)

    d = tempfile.mkdtemp(prefix="jo-edge-mig-")
    path = os.path.join(d, "t.db")
    con = sqlite3.connect(path)
    con.executescript(SCHEMA)
    con.executemany("INSERT INTO entities VALUES (?)", [(x,) for x in "ABCDEFGH"])
    rel = "INSERT INTO entity_relationships (src_entity_id,dst_entity_id,rel_type,weight,evidence_uid) VALUES (?,?,?,?,?)"
    con.executemany(rel, [
        ("A", "B", "co_mention", 0.75, "u1"),   # one legacy write: seeded 0.75, unchanged
        ("A", "C", "co_mention", 1.5, "u2"),    # summed past 1: seeded NULL, kept 1.5
        ("A", "D", "co_mention", 0.4, None),    # no source: left alone
        ("E", "F", "co_mention", 1.5, "u3"),    # already has evidence: two origins
        ("G", "H", "co_mention", 2.0, "u4"),    # already has evidence: one origin twice
    ])
    con.commit()
    con.close()

    # dry run without the evidence table: read-only, nothing created
    buf = io.StringIO()
    st = run(path, False, buf)
    check(st["seed_rows"] == 4, "dry run (no table) seed_rows %r" % st["seed_rows"])
    con = sqlite3.connect(path)
    check(not table_exists(con, "entity_edge_evidence"), "dry run created the evidence table")
    for stmt in EDGE_EV_DDL.split(";"):
        if stmt.strip():
            con.execute(stmt)
    ev = ("INSERT INTO entity_edge_evidence (src_entity_id,dst_entity_id,rel_type,"
          "evidence_uid,origin,weight) VALUES (?,?,?,?,?,?)")
    con.executemany(ev, [
        ("E", "F", "co_mention", "u3", "o1", 0.75),
        ("E", "F", "co_mention", "u5", "o2", 0.75),
        ("G", "H", "co_mention", "u4", "o1", 0.75),
        ("G", "H", "co_mention", "u6", "o1", 0.5),
    ])
    con.commit()
    con.close()

    buf = io.StringIO()
    st = run(path, False, buf)
    check(st["seed_rows"] == 2, "dry run seed_rows %r" % st["seed_rows"])
    check(st["seed_rows_unknown_weight"] == 1, "dry run unknown %r" % st["seed_rows_unknown_weight"])
    check(st["edges_derived"] == 3, "dry run derived %r" % st["edges_derived"])
    check(st["edges_weight_changed"] == 2, "dry run changed %r" % st["edges_weight_changed"])
    check(st["edges_without_evidence_uid"] == 1, "no-uid count %r" % st["edges_without_evidence_uid"])
    check(st["edges_left_unknown"] == 1, "unknown-left %r" % st["edges_left_unknown"])
    con = sqlite3.connect(path)
    check(con.execute("SELECT COUNT(*) FROM entity_edge_evidence").fetchone()[0] == 4,
          "dry run wrote evidence rows")
    check(con.execute("SELECT weight FROM entity_relationships WHERE src_entity_id='E'").fetchone()[0] == 1.5,
          "dry run changed a weight")
    con.close()

    buf = io.StringIO()
    st = run(path, True, buf)
    check(st["seeded"] == 2, "apply seeded %r" % st.get("seeded"))
    con = sqlite3.connect(path)
    w = dict(((s + d), x) for s, d, x in con.execute(
        "SELECT src_entity_id,dst_entity_id,weight FROM entity_relationships"))
    check(abs(w["AB"] - 0.75) < 1e-9, "AB %r" % w["AB"])
    check(w["AC"] == 1.5, "AC (unknown weight) must keep 1.5, got %r" % w["AC"])
    check(w["AD"] == 0.4, "AD (no evidence_uid) touched: %r" % w["AD"])
    check(abs(w["EF"] - 0.9375) < 1e-9, "EF two origins %r" % w["EF"])
    check(abs(w["GH"] - 0.75) < 1e-9, "GH one origin twice %r" % w["GH"])
    row = con.execute("SELECT origin,weight FROM entity_edge_evidence"
                      " WHERE src_entity_id='A' AND dst_entity_id='C'").fetchone()
    check(row == ("u2", None), "AC seed row %r" % (row,))
    con.close()

    # idempotent
    buf = io.StringIO()
    st = run(path, True, buf)
    check(st["seeded"] == 0 and st["edges_weight_changed"] == 0,
          "second apply not a no-op: %r" % st)

    # the live path is refused without --live-db
    rc = main(["--db", live_db_path()], exit_ok=True)
    check(rc == 2, "live DB not refused (rc %r)" % rc)

    for f in os.listdir(d):
        os.unlink(os.path.join(d, f))
    os.rmdir(d)
    if fails:
        for f in fails:
            print("FAIL:", f)
        print("migrate_edge_evidence self-test: %d failure(s)" % len(fails))
        return 1
    print("migrate_edge_evidence self-test: ok")
    return 0


def main(argv=None, exit_ok=False):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--db", help="path to the SQLite database (a scratch copy or $JO_DB)")
    ap.add_argument("--apply", action="store_true", help="write (default: dry run, read-only)")
    ap.add_argument("--live-db", action="store_true",
                    help="allow the live database (<repo>/data/japanmap.db)")
    ap.add_argument("--self-test", action="store_true", help="run the scratch-DB self-test and exit")
    a = ap.parse_args(argv)
    if a.self_test:
        return self_test()
    if not a.db:
        ap.error("--db is required (or --self-test)")
    if is_live(a.db) and not a.live_db:
        print("migrate_edge_evidence: %s is the live database; refused without --live-db "
              "(stop the server and back it up first)" % a.db, file=sys.stderr)
        return 2
    if not os.path.exists(a.db):
        print("migrate_edge_evidence: %s: no such file" % a.db, file=sys.stderr)
        return 2
    run(a.db, a.apply)
    return 0


if __name__ == "__main__":
    sys.exit(main())
