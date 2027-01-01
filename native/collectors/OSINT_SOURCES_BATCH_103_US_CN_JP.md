# Batch 103 — US, China and Japan entity-level records (1,114 rows)

Measured 2027-01-01 on main 5f328e80. Eight beats, each written by one agent,
probed with `tools/probe_hp_batch.py --check-filter`, then every row run
through the engine (`tools/audit_batch_emit.py`, `JO_PAGE_MAX=3`). Per-row
readings: `docs/verified-sources-batch103.tsv`. Manifests, with the rejected
rows and their readings at the foot of each:
`docs/candidate-sources-batch103.<beat>.txt`.

| beat | table | rows | entity pivots | stored in the audit | hosts | main hosts |
|---|---|---:|---:|---:|---:|---|
| usfedreg | hp3b103_usfedreg | 104 | 65 | 72,676 | 22 | EPA ECHO/FRS/PPLS, NHTSA, PHMSA, FDA, FSIS, FCC OPIF, NPPES, FARA, USCG PSIX, FMCSA SAFER, DOL EFAST2, state environmental ArcGIS |
| usmoney | hp3b103_usmoney | 177 | 140 | 8,991,207 | 38 | USAspending, Treasury Fiscal Data, IRS EO BMF / 990-N / revocations / SOI extracts, SBA PPP, SAM.gov search, state and city Socrata checkbooks and campaign finance |
| uscourts | hp3b103_uscourts | 152 | 26 | 1,701,881 | 46 | state legislature web services (OR, WA, MA, VA, VT, UT, MT), SCOTUS dockets, @unitedstates legislators, MSHA dockets, NYC/Chicago/Seattle oversight registers |
| cnrec2 | hp3b103_cnrec2 | 141 | 108 | 47,751 | 10 | Eastmoney data center (F10 by stock code, reverse lookups by holder/person/counterparty, IPO pipeline), SSE, BSE, CFA China, INE |
| cnopen | hp3b103_cnopen | 163 | 9 | 760,890 | 40 | HKMA, EMSD, C&SD, HKO, OFCA, FEHD, FSD, AFCD, MTR and other data.gov.hk publishers, Macau |
| jpcorp2 | hp3b103_jpcorp2 | 115 | 10 | 1,875,253 | 33 | WAM NET, MHLW (iryou net hours, import-food violations), Customs, JPX, NITE, prefectural licence registers |
| jplocal | hp3b103_jplocal | 160 | 34 | 100,546 | 11 | Tokyo metropolitan data API (ward licence registers, name pivots), prefectural/municipal ArcGIS FeatureServers |
| jpscience | hp3b103_jpscience | 102 | 57 | 72,817 | 31 | JMA data, PDBj, DDBJ, JODC, CiNii, UMIN, MassBank |

Engine verdicts: 1,113 OK, 1 EMPTY_UPSTREAM (the MTR bus schedule answers
`busStop: []` outside service hours; the upstream's own empty, kept).

## Found and fixed while integrating

- **`{q}` in a JSON body.** The engine percent-encodes `{q}` everywhere; only
  `{Q}` is raw (JSON-escaped in a JSON body). 34 Tokyo metro API pivots spelled
  `{q}` and matched nothing for any Japanese name while the probe, which put
  the raw entity in for every token, passed them. The rows now use `{Q}`, and
  `probe_hp_batch.py` expands body tokens as `hp_expand_ctx()` does (`{q}`
  percent-encoded, `{Q}` raw, `{qjson}` JSON-escaped, `{qsql}` SQL-escaped),
  with fixtures.
- **AFCD pesticide licensees** is a UTF-16 tab-separated file: `charset=UTF-16`.
- **CiNii Books holders** ignores `count` and `p` and answers every holding
  library at once: the paging that repeated the same 121 libraries is gone.
- **UID collisions** left in the readings are records the upstreams repeat
  byte for byte, measured against the raw answers: HKFSD accepted
  installations (169 duplicate lines = 8,052 − 7,883), EMSD certified products
  (16), HKMA ATM/SSM locators (within one page), PHMSA orders (1), USAspending
  funding (2), Eastmoney top holders (8 groups), Checkbook NYC (2), CiNii
  holders (3 libraries listed twice); the MHLW and NITE spreadsheet identities
  are nearly every column.
- **`lint-sources dup-endpoint`** no longer reads an XML namespace in a SOAP
  body (`xmlns:soap12=…w3.org/2003/05/soap-envelope`, the PSIX service's own
  `xmlns="https://cgmix.uscg.mil"`) as a fetched URL.
- The SSE IPO-review hop asks a different `sqlId` for the project's
  disclosure files and is marked `detail-self-hop-ok` with its measurement.

## Removed at integration (readings kept in the manifests)

- Grants.gov by CFDA and by agency: the same endpoint as `US_FEDERAL_GRANTS`.
- MAFF pesticide name search: the form POST answers 302 and the engine lands
  on HTTP 404.
- MOJ specified-skills support organisations (xlsx): five stray valued cells
  out to column XDL make the faithful conversion 16,340 columns wide; killed
  for memory.
- MSHA Inspections (74 MB zip) and the IRS SOI Form 990 extract (59 MB zip):
  UNMEASURED, killed for memory at ~14 GB in a 15 GB container at one job.

Hosts that refused or needed a key are listed in each manifest's header and
rejected block (OSHA IMIS WAF, CBP rulings 403, data.dol.gov and ATTAINS keys,
DOJ press API behind the browser agent, iowacourts.gov 403 to the default
agent, and others).
