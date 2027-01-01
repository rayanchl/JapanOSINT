#!/usr/bin/env python3
"""Probe every candidate once with the URL the engine will use.

    frtab_probe.py POOL.json PROBE.jsonl

Appends one line per resource: v (OK, EMPTY, HTTP:<code>, ERR:<type>), n (the
API's meta.total) and the first 100 rows. Resumes: OK, EMPTY, 404 and 410 (the
producer deleted it) are not asked again. About six requests a second.
"""
import concurrent.futures
import json
import os
import sys
import threading
import urllib.error

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import jo_http  # noqa: E402

URL = "https://tabular-api.data.gouv.fr/api/resources/%s/data/?__id__sort=asc&page=1&page_size=200"


def main(pool, out):
    done = {}
    if os.path.exists(out):
        with open(out, encoding="utf-8") as fh:
            for line in fh:
                o = json.loads(line)
                done[o["rid"]] = o["v"]
    with open(pool, encoding="utf-8") as fh:
        todo = [r["rid"] for r in json.load(fh) if done.get(r["rid"]) not in ("OK", "EMPTY", "HTTP:404", "HTTP:410")]
    pacer, lock = jo_http.Pacer(160), threading.Lock()
    with open(out, "a", encoding="utf-8") as f:
        def go(rid):
            o = {"rid": rid}
            try:
                _st, _ct, raw, _h = jo_http.request(URL % rid, timeout=45, pacer=pacer, mode="json")
                d = json.loads(raw)
                o.update(v="OK" if d["data"] else "EMPTY", n=d["meta"]["total"], rows=d["data"][:100])
            except urllib.error.HTTPError as e:
                o.update(v="HTTP:%d" % e.code, b=e.read()[:200].decode("utf-8", "replace"))
            except Exception as e:  # noqa: BLE001 - the reading IS the error
                o.update(v="ERR:" + type(e).__name__, b=str(e)[:150])
            with lock:
                f.write(json.dumps(o, ensure_ascii=False) + "\n")
                f.flush()
        with concurrent.futures.ThreadPoolExecutor(6) as ex:
            list(ex.map(go, todo))
    print("probed", len(todo))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(*sys.argv[1:])
