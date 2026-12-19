#!/usr/bin/env python3
"""The one line that states the registered source count, generated from the
floor files instead of typed by hand.

The count in CLAUDE.md was hand-typed after every merge, with the arithmetic
that produced it, and drifted from the floors more than once. The floors are
what the gates measure: tools/registry-floor.txt is the binary's registry
(`make registry-floor-record`), tools/source-floor.txt what lint_sources.py
reads statically (`make source-floor-record`). This tool writes the line
between two markers in a file; the prose around it (the history of how the
count moved) stays hand-written.

    <!-- source-count:begin (generated: make source-count-line; do not edit) -->
    **Registered source count: 255,546** ...
    <!-- source-count:end -->

Usage (run from native/):
    tools/source_count_line.py                 print the line
    tools/source_count_line.py --write FILE..  replace the marked line in FILE
    tools/source_count_line.py --check FILE..  exit 1 when FILE's line is stale
    tools/source_count_line.py --self-test
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
BEGIN = "<!-- source-count:begin (generated: make source-count-line; do not edit) -->"
END = "<!-- source-count:end -->"
BLOCK_RE = re.compile(r"<!-- source-count:begin[^>]*-->\n.*?\n<!-- source-count:end -->", re.S)


def read_floor(name, tools_dir=HERE):
    with open(os.path.join(tools_dir, name), encoding="utf-8") as f:
        txt = f.read().strip()
    if not re.fullmatch(r"\d+", txt):
        raise SystemExit(f"{name}: not a single count: {txt!r}")
    return int(txt)


def line(registry, static):
    s = (f"**Registered source count: {registry:,}** (the binary's registry, "
         f"`native/tools/registry-floor.txt`, recorded by `make registry-floor-record`)")
    if static != registry:
        s += (f"; `make source-count`, which reads the C statically, gives {static:,} "
              f"(`native/tools/source-floor.txt`): it does not see rows registered from "
              f"tables at load time")
    return s + "."


def block(text_line):
    return f"{BEGIN}\n{text_line}\n{END}"


def apply(text, text_line):
    """Return text with its marked block replaced; None when it has none."""
    if not BLOCK_RE.search(text):
        return None
    return BLOCK_RE.sub(lambda _m: block(text_line), text, count=1)


def self_test():
    assert line(255546, 255528).startswith("**Registered source count: 255,546**")
    assert "255,528" in line(255546, 255528)
    assert "statically" not in line(10, 10)
    doc = "# T\n\n" + block("old 1") + "\n\nhistory stays.\n"
    new = apply(doc, line(12, 12))
    assert new == "# T\n\n" + block(line(12, 12)) + "\n\nhistory stays.\n"
    assert apply(new, line(12, 12)) == new, "idempotent"
    assert apply("no markers\n", "x") is None
    print("source_count_line self-test: ok")
    return 0


def main(argv):
    if argv[:1] == ["--self-test"]:
        return self_test()
    cur = line(read_floor("registry-floor.txt"), read_floor("source-floor.txt"))
    if not argv:
        print(cur)
        return 0
    mode, files = argv[0], argv[1:]
    if mode not in ("--write", "--check") or not files:
        sys.exit(__doc__)
    rc = 0
    for path in files:
        with open(path, encoding="utf-8") as f:
            text = f.read()
        new = apply(text, cur)
        if new is None:
            print(f"{path}: no source-count markers", file=sys.stderr)
            rc = 1
        elif new != text:
            if mode == "--write":
                with open(path, "w", encoding="utf-8", newline="") as f:
                    f.write(new)
                print(f"{path}: source count line written")
            else:
                print(f"{path}: source count line is stale; run `make source-count-line`",
                      file=sys.stderr)
                rc = 1
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
