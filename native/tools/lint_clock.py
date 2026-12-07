#!/usr/bin/env python3
"""lint_clock.py — lib/joclock.h is the ONE clock / time-format header.

Fails (exit 1) when native/core, native/lib or native/collectors/pod grows

  * a private clock wrapper: a function whose first lines call clock_gettime()
    or gettimeofday() and return a value (use jo_mono_ms() / jo_wall_ms()), or
  * a C strftime() that renders an ISO-8601 timestamp ("%Y-%m-%dT..."): use
    jo_iso_now_s / jo_iso_now_ms0 / jo_iso_epoch_s / jo_iso_fmt.

SQL strftime('%Y-...','now') is a string literal handed to sqlite and is not
flagged. Deliberate exception: `/* clock-ok: <reason> */` on the flagged line
(for a wrapper, the function's opening line).

  tools/lint_clock.py              # exit 1 on any finding
  tools/lint_clock.py --self-test
"""
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.dirname(HERE)
ROOTS = ["core", "lib", os.path.join("collectors", "pod")]
EXTS = (".c", ".h", ".inc")
SKIP = {os.path.join("lib", "joclock.h")}

FUNC = re.compile(r'^[A-Za-z_][\w \t\*]*\b\w+\s*\([^;{}]*\)\s*\{', re.M)
CLOCKCALL = re.compile(r'\b(?:clock_gettime|gettimeofday)\s*\(')
ISO_STRFTIME = re.compile(r'(?<![\'"\w])strftime\s*\([^;]*?"%Y-%m-%dT')


def scan_text(rel, text):
    out = []
    lines = text.split("\n")
    for m in FUNC.finditer(text):
        ln = text.count("\n", 0, m.start()) + 1
        head = lines[ln - 1]
        if re.match(r'\s*(if|for|while|switch)\b', head):
            continue
        body = "\n".join(lines[ln - 1:ln + 7])
        end = re.search(r'^\}', body, re.M)
        if end:
            body = body[:end.start()]
        if CLOCKCALL.search(body) and re.search(r'\breturn\b', body):
            if "clock-ok" in head:
                continue
            out.append("%s:%d: private clock wrapper — use jo_mono_ms()/jo_wall_ms() (lib/joclock.h)" % (rel, ln))
    for m in ISO_STRFTIME.finditer(text):
        ln = text.count("\n", 0, m.start()) + 1
        if "clock-ok" in lines[ln - 1]:
            continue
        out.append("%s:%d: private ISO-8601 strftime — use jo_iso_* (lib/joclock.h)" % (rel, ln))
    return out


def main():
    if "--self-test" in sys.argv:
        return self_test()
    bad = []
    for r in ROOTS:
        for d, _, fs in os.walk(os.path.join(NATIVE, r)):
            for f in sorted(fs):
                if not f.endswith(EXTS):
                    continue
                p = os.path.join(d, f)
                rel = os.path.relpath(p, NATIVE)
                if rel in SKIP:
                    continue
                bad.extend(scan_text(rel, open(p, encoding="utf-8", errors="replace").read()))
    for b in bad:
        sys.stderr.write(b + "\n")
    if bad:
        sys.stderr.write("lint_clock: %d finding(s)\n" % len(bad))
        return 1
    print("lint_clock: 0 findings (one clock header: lib/joclock.h)")
    return 0


def self_test():
    wrap = "static long long now_x(void) {\n  struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);\n  return t.tv_sec;\n}\n"
    assert len(scan_text("a.c", wrap)) == 1, "wrapper must be flagged"
    ok = wrap.replace("{\n", "{ /* clock-ok: test */\n", 1)
    assert not scan_text("a.c", ok), "marker must exempt"
    inline = "void f(void) {\n  struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);\n  g(t.tv_sec);\n}\n"
    assert not scan_text("a.c", inline), "inline timing without return is not a wrapper"
    iso = '  strftime(buf, n, "%Y-%m-%dT%H:%M:%SZ", &tm);\n'
    assert len(scan_text("a.c", iso)) == 1, "ISO strftime must be flagged"
    assert not scan_text("a.c", iso.rstrip() + " /* clock-ok: local */\n"), "marker must exempt"
    assert not scan_text("a.c", '  strftime(buf, n, "%Y%m%d", &tm);\n'), "date-only is a different format"
    assert not scan_text("a.c", '"SELECT strftime(\'%Y-%m-%dT%H:%M:%SZ\',\'now\')"'), "SQL strftime is not C"
    print("lint_clock: self-test ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
