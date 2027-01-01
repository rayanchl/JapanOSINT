#!/usr/bin/env python3
"""Candidates for a data.gouv.fr tabular-API batch, from the daily catalogue.

    frtab_pool.py DATASETS.csv RESOURCES.csv ORGANIZATIONS.csv OUT.json

The three exports are resources of the dataset catalogue-des-donnees-de-data-gouv-fr
(374 MB, 1.16 GB and 7 MB on 2027-01-01). Check the sizes: a cut download reads
as a smaller catalogue. Kept: main files uploaded to data.gouv.fr itself (a
harvested or portal-hosted file is usually a portal row already), parsed into a
table, of an organisation data.gouv.fr marks public-service or local-authority,
neither private nor archived nor already named in a collector.

One table per dataset (newest year in the title, then newest, then largest);
then, marked extra=1, up to three more differently-titled tables of each
public-service dataset. Left out by title: documentation, one-row buyer-profile
stubs, municipal address bases (all in the national BAN), AGEC and fleet forms.
"""
import collections
import csv
import json
import os
import re
import sys
import unicodedata

NATIVE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DOC = re.compile(r"dictionn|notice|metadon|lisez|readme|nomenclature|description|documentation|descriptif|lexique|glossaire"
                 r"|modele|template|exemple|\btest\b|schema des|variables|legende|codebook|sommaire")
BUYER = re.compile(r"profil (d )?acheteur|marches publics info|^decp")
FORMS = re.compile(r"adresses? locales?|\bbal\b|base adresse|reemploi|agec\b|faibles emissions")
SERIES = re.compile(r"iot data|menus|plats des|audiences mensuelles|plots radars|\bold\b|boris|adresses? locales?|agec|reemploi"
                    r"|faibles emissions|sites indisponibles|ecosysteme numerique")
MONTHS = re.compile(r"\d+|janvier|fevrier|mars|avril|mai|juin|juillet|aout|septembre|octobre|novembre|decembre")
DS = ("title", "slug", "organization", "harvest.backend", "tags", "metric.views")


def n(s):
    return re.sub(r"[^a-z0-9]+", " ", unicodedata.normalize("NFKD", s.lower()).encode("ascii", "ignore").decode()).strip()


def registered():
    rids, slugs = set(), set()
    for dp, _, fs in os.walk(os.path.join(NATIVE, "collectors")):
        for fn in fs:
            with open(os.path.join(dp, fn), encoding="utf-8", errors="replace") as fh:
                t = fh.read()
            if "data.gouv.fr" in t:
                rids.update(re.findall(r'data\.gouv\.fr/[^"]*?([0-9a-f]{8}-[0-9a-f-]{27})', t))
                slugs.update(re.findall(r"data\.gouv\.fr/(?:fr/)?datasets/([a-z0-9-]+)", t))
    return rids, slugs


def newest(r):
    y = [int(x) for x in re.findall(r"(?<!\d)(20[0-3]\d)(?!\d)", r["rtitle"])]
    return (max(y) if y else 0, r["mod"][:10], int(r["size"] or 0))


def main(ds_csv, res_csv, org_csv, out):
    csv.field_size_limit(10 ** 9)

    def read(p):
        return csv.DictReader(open(p, encoding="utf-8"), delimiter=";")
    org = {r["name"]: r["badges"] for r in read(org_csv)}
    ds = {r["id"]: {k: r[k] for k in DS} for r in read(ds_csv)}
    rids, slugs = registered()
    by, regsha = collections.defaultdict(list), set()
    for r in read(res_csv):
        if r["id"] in rids:
            regsha.add(r["checksum.value"] or r["id"])   # no checksum: the file is only itself
            continue
        if not r["url"].startswith("https://static.data.gouv.fr/") or "analysis:parsing:parsing_table" not in (r["extras"] or ""):
            continue
        x, d = json.loads(r["extras"]), ds.get(r["dataset.id"])
        if not d or not x.get("analysis:parsing:parsing_table") or x.get("analysis:parsing:error"):
            continue
        b = org.get(d["organization"]) or ""
        if not re.search("public-service|local-authority", b) or d["harvest.backend"] or r["type"] != "main" \
                or r["dataset.private"] == "True" or r["dataset.archived"] != "False":
            continue
        by[r["dataset.id"]].append(dict(rid=r["id"], rtitle=r["title"], sha=r["checksum.value"] or r["id"], mod=r["modified"],
                                        size=r["filesize"], schema=r["schema_name"] or "", national="public-service" in b, d=d))
    sha, titles, base = set(regsha), set(), []
    best = [max(v, key=newest) for v in ([r for r in v if r["d"]["slug"] not in slugs and r["sha"] not in regsha
                                          and not DOC.search(n(r["rtitle"])) and not re.search(r"\btest\b|essai", n(r["d"]["title"]))]
                                         for v in by.values()) if v]
    for r in sorted(best, key=lambda r: -int(r["d"]["metric.views"] or 0)):
        t = (n(r["d"]["title"]), r["d"]["organization"])
        text, size = "%s %s %s" % (t[0], n(r["rtitle"]), n(r["schema"])), int(r["size"] or 0)
        if r["sha"] in sha or t in titles:
            continue
        sha.add(r["sha"])
        titles.add(t)
        if size >= 400 and not FORMS.search(text) and not (size < 1500 and BUYER.search(text)):
            base.append(r)
    have, extra = {r["rid"] for r in base}, []
    for v in by.values():
        seen = set()
        for r in sorted(v, key=lambda r: (r["mod"][:10], int(r["size"] or 0)), reverse=True):
            # another edition of a table is the same table: compare titles without digits and months
            t = MONTHS.sub("", n(r["rtitle"])).strip()
            if not r["national"] or r["rid"] in have or r["sha"] in sha or t in seen or int(r["size"] or 0) < 2000 \
                    or DOC.search(n(r["rtitle"])) or SERIES.search(n(r["d"]["title"] + " " + r["rtitle"])):
                continue
            seen.add(t)
            sha.add(r["sha"])
            extra.append(dict(r, extra=1))
            if len(seen) == 3:
                break
    print(len(base), "datasets,", len(extra), "further tables")
    with open(out, "w", encoding="utf-8") as f:
        json.dump(base + extra, f, ensure_ascii=False)


if __name__ == "__main__":
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(*sys.argv[1:])
