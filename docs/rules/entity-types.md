<!-- Current rule set for: entity-type labels on pivots (one vocabulary). CLAUDE.md section 5 is the summary. -->

## Entity types: one vocabulary

Owner's decision 2026-12-13: a pivot's entity types have ONE source of truth,
the router's label (`core/route_types.{c,h}`). Before, the card
(`core/source_card.c`, DB column `sources.entity_types`) had its own
parameter-name table, so a name added to one table labelled a row in that
system only (a CVE search was `cve` to the router and untyped to the card).

### The vocabulary

26 router types: `ip domain url email phone asn subnet hash cve mac
coordinates crypto person company username address vessel flight tax_id
vehicle document package security date country identifier`, written
`primary|accepted`; `*` = a free-text search (never refused by type, offered
for none).

A pivot's label comes from, in this order of authority:

1. the hand table `RT_TABLE` + `core/route_labels.def` (decides alone when a
   row is there);
2. hpengine's `want` gate (primary);
3. the name each entity token is bound to, looked up in THE parameter table
   `RT_PARAMS` (accepted). The name is read from `?name={q}`, `/name/{q}`,
   `"name":"{Q}"`, and behind quotes, operators and functions
   (`field:"{q}"`, `LIKE`, `contains()`, DKAN `conditions[…]`);
   `{qh}` is a domain, `{qu}` an email;
4. the declared accepts: `source_def.accepts`, else `core/source_accepts.c`
   (accepted). Written in router words (`ip,asn`, `tax_id`, `person,*`); the
   card's old words stay as aliases: `domain_ip` → domain,ip; `place` →
   address; `aircraft` → flight; `text` → `*`.

A free-text name or a declared `text`/`*` makes a row `*` only when nothing
else types it. Never take a type from a source's id or description.

### The card mask is derived

`route_card_bits()` is the one mapping: ip/domain/url/asn/subnet →
`domain_ip`; company/tax_id → `company`; address/coordinates → `place`;
flight → `aircraft`; person, email, phone, vessel, document → themselves;
`*` → `text`; every other type → no bit. The card's `entity_types` (DB
column, `/api/sources` search, `svec_compatible`, the pipeline's round menu)
is that function of the router label and nothing else; `entity_provenance`
records the facts (`want:ip,param:domain,declared:…,table:…`).

### Procedure after any name or label change

1. `make && JO_UNIT_ONLY='^test_(source_card|route_types)$' make unit`
   (JO_DB on a scratch file).
2. `bin/japanosint --list-pivots > NEW.tsv` and the same from the binary
   before the change (OLD.tsv); then
   `python3 tools/diff_pivot_labels.py OLD.tsv NEW.tsv --summary`. It prints
   NEW / CHANGED / REMOVED for the card column (4) and the router column
   (10) and exits non-zero on any CHANGED/REMOVED id not given in
   `--allow ID,...`.
3. Every CHANGED label goes in the commit message with its reason. Every new
   typed label is reviewed against the row's URL (printed by the tool); `*`
   labels may be sampled.
4. A routing change is also measured with
   `japanosint --route-eval docs/routing-eval.tsv` before and after.
