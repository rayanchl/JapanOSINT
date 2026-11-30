#!/usr/bin/env python3
"""Generate docs/ENVIRONMENT.md: every environment variable the native tree reads.

<<<<<<< HEAD
Scans native/{core,lib,collectors,main.c,registry.c} for getenv("NAME"), the
ONE typed reader lib/joenv.h (jo_env_ll/long/int/double[_strict], jo_env_bool,
jo_env_str: "NAME", default, min, max) and the few surviving domain wrappers
(env_days) / jo_env. A default is reported only when the call site spells a
literal; the accepted range is reported from the reader's min/max when the call
site spells them (a name or an expression of capitals, e.g. INT_MAX). It is a
=======
Scans native/{core,lib,collectors,main.c,registry.c} for getenv("NAME"), jo_getenv("NAME") (a
credential a workspace key can supply, lib/joenv.c) and the
helper forms env_int/env_long/env_ll/env_double/env_days/env_pos/env_nonempty/
env_truthy/env_str/jo_env/sanc_env_int ("NAME", default). A default is reported
only when the call site spells a literal; otherwise the cell says "-". It is a
>>>>>>> origin/main
static scan, so a name built at runtime (snprintf into a buffer, then getenv) is
NOT seen — the page says so.

  gen_env_doc.py            write docs/ENVIRONMENT.md
  gen_env_doc.py --check    exit 1 (and say why) if the file on disk is stale
"""
import os, re, sys, collections

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.dirname(HERE)
OUT = os.path.join(os.path.dirname(NATIVE), "docs", "ENVIRONMENT.md")
ROOTS = ["core", "lib", "collectors", "main.c", "registry.c"]
EXTS = (".c", ".h", ".inc")

<<<<<<< HEAD
READER = r"jo_env_(?:ll|long|int|double)(?:_strict)?|jo_env_bool|jo_env_str"
HELPERS = r"(?:getenv|jo_env|env_days|" + READER + r")"
CALL = re.compile(r'\b(' + HELPERS + r')\s*\(\s*"([A-Z][A-Z0-9_]*)"')
NUM = re.compile(r'^\(?-?\d[\d.]*[uUlLfF]*\)?$|^"[^"]*"$|^(?:true|false)$')
# A page-ceiling knob handed to lib/pagewalk.c as a string (pw_page_ceiling /
# pw_walk_list legacy_env); pagewalk reads it with jo_env_int_strict(1..INT_MAX).
LEGACY_PAGE = re.compile(r'^[^/\n]*"(JO_[A-Z0-9_]+_PAGE_MAX)"', re.M)
BOUND = re.compile(r'^[-+*/<>()\sA-Z0-9_.]+$')


def call_args(text, i):
    """Top-level comma-separated args of the call whose '(' precedes index i's
    first argument (i = end of the matched NAME literal)."""
    out, depth, cur, instr = [], 0, "", None
    while i < len(text):
        ch = text[i]
        if instr:
            cur += ch
            if ch == "\\": cur += text[i + 1]; i += 1
            elif ch == instr: instr = None
        elif ch in "\"'":
            instr = ch; cur += ch
        elif ch == "(":
            depth += 1; cur += ch
        elif ch == ")":
            if depth == 0: out.append(cur.strip()); return out
            depth -= 1; cur += ch
        elif ch == "," and depth == 0:
            out.append(cur.strip()); cur = ""
        else:
            cur += ch
        i += 1
    return out
=======
HELPERS = r"(?:getenv|jo_getenv|jo_env|env_int|env_long|env_ll|env_double|env_days|env_pos|env_nonempty|env_truthy|env_str|sanc_env_int)"
CALL = re.compile(r'\b(' + HELPERS + r')\s*\(\s*"([A-Z][A-Z0-9_]*)"\s*(?:,\s*([^,)]*(?:\([^)]*\))?[^,)]*))?')
NUM = re.compile(r'^\(?-?\d[\d.]*[uUlLfF]*\)?$|^"[^"]*"$|^(?:true|false)$')
>>>>>>> origin/main


def files():
    for r in ROOTS:
        p = os.path.join(NATIVE, r)
        if os.path.isfile(p):
            yield p
        for d, _, fs in os.walk(p):
            for f in sorted(fs):
                if f.endswith(EXTS):
                    yield os.path.join(d, f)


def scan():
    where = collections.defaultdict(set)
    defaults = collections.defaultdict(set)
<<<<<<< HEAD
    ranges = collections.defaultdict(set)
=======
>>>>>>> origin/main
    for path in sorted(set(files())):
        rel = os.path.relpath(path, NATIVE).replace(os.sep, "/")
        try:
            text = open(path, encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        for m in CALL.finditer(text):
<<<<<<< HEAD
            fn, name = m.group(1), m.group(2)
            where[name].add(rel)
            if fn in ("getenv", "jo_env"):
                continue
            args = call_args(text, m.end())          # args after the NAME literal
            if args and args[0] == "":                # `"NAME", d` -> ["", " d", ...]
                args = args[1:]
            dflt = args[0] if args else None
            if dflt is not None and NUM.match(dflt):
                defaults[name].add(dflt)
            if re.fullmatch(READER, fn) and len(args) >= 3 and fn not in ("jo_env_bool", "jo_env_str"):
                lo, hi = args[1], args[2]
                if BOUND.match(lo) and BOUND.match(hi):
                    ranges[name].add("%s..%s" % (lo, hi))
        for m in LEGACY_PAGE.finditer(text):
            if m.group(1) != "JO_PAGE_MAX":
                where[m.group(1)].add(rel)
                ranges[m.group(1)].add("1..INT_MAX")
    return where, defaults, ranges


def render(where, defaults, ranges):
=======
            fn, name, dflt = m.group(1), m.group(2), m.group(3)
            where[name].add(rel)
            if fn not in ("getenv", "jo_getenv", "jo_env") and dflt is not None:
                d = dflt.strip()
                if NUM.match(d):
                    defaults[name].add(d)
    return where, defaults


def render(where, defaults):
>>>>>>> origin/main
    def fmt_files(fs):
        fs = sorted(fs)
        # Collectors are numerous; collapse a long list rather than print 400 paths.
        if len(fs) > 4:
            return ", ".join("`%s`" % f for f in fs[:3]) + " and %d more" % (len(fs) - 3)
        return ", ".join("`%s`" % f for f in fs)
    out = [
        "# Environment variables",
        "",
        "<!-- GENERATED by native/tools/gen_env_doc.py — do not edit; run `make env-doc-check` "
        "(or the script) to refresh. -->",
        "",
        "Every variable the native tree reads, found by a static scan of `core/`, `lib/`, "
<<<<<<< HEAD
        "`collectors/`, `main.c` and `registry.c` for `getenv(\"NAME\")` and "
        "the typed reader `lib/joenv.h` (`jo_env_ll`/`jo_env_long`/`jo_env_int`/`jo_env_double`, "
        "their `_strict` forms, `jo_env_bool`, `jo_env_str`) and `jo_env`. **Default** is shown only where "
        "the call site spells a literal (a blank means the default is computed, handled by the caller, or "
        "the variable is optional). **Range** is the reader's min..max as spelled at the call site: "
        "unset/empty gives the default, garbage gives the default with one stderr line, and out of range "
        "is clamped (or, for `_strict` readers, gives the default). Names assembled at runtime are not "
        "seen by a text scan.",
        "",
        "%d variables. A first-boot subset, with example values, is in `.env.example`." % len(where),
        "",
        "| Variable | Default | Range | Read in |",
        "| --- | --- | --- | --- |",
    ]
    for name in sorted(where):
        d = ", ".join("`%s`" % x for x in sorted(defaults.get(name, ())))
        r = ", ".join("`%s`" % x for x in sorted(ranges.get(name, ())))
        out.append("| `%s` | %s | %s | %s |" % (name, d or "", r, fmt_files(where[name])))
=======
        "`collectors/`, `main.c` and `registry.c` for `getenv(\"NAME\")` and the "
        "`env_int`/`env_long`/`env_ll`/`env_double`/`env_days`/`env_pos`/`env_nonempty`/`env_truthy`/"
        "`env_str`/`jo_env`/`sanc_env_int` helpers. **Default** is shown only where the call site "
        "spells a literal (a blank means the default is computed, handled by the caller, or the "
        "variable is optional). Names assembled at runtime are not seen by a text scan.",
        "",
        "%d variables. A first-boot subset, with example values, is in `.env.example`." % len(where),
        "",
        "| Variable | Default | Read in |",
        "| --- | --- | --- |",
    ]
    for name in sorted(where):
        d = ", ".join("`%s`" % x for x in sorted(defaults.get(name, ())))
        out.append("| `%s` | %s | %s |" % (name, d or "", fmt_files(where[name])))
>>>>>>> origin/main
    out.append("")
    return "\n".join(out)


def main():
<<<<<<< HEAD
    where, defaults, ranges = scan()
    text = render(where, defaults, ranges)
=======
    where, defaults = scan()
    text = render(where, defaults)
>>>>>>> origin/main
    if "--check" in sys.argv:
        cur = open(OUT, encoding="utf-8").read() if os.path.exists(OUT) else None
        if cur != text:
            sys.stderr.write("docs/ENVIRONMENT.md is %s; run: python3 native/tools/gen_env_doc.py\n"
                             % ("missing" if cur is None else "stale"))
            return 1
        print("docs/ENVIRONMENT.md is current (%d variables)" % len(where))
        return 0
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(text)
    print("wrote %s (%d variables)" % (OUT, len(where)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
