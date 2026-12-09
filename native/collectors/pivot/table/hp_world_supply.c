/* collectors/pivot/table/hp_world_supply.c — supply-chain production sites.
 *
 * Wikidata's factory class tree as a registry of production facilities, for
 * the supply-chain-facilities map layer (core/layers.def). The OSIRIS
 * "SCM suppliers" panel this replaces was a hand-made list of fourteen sites
 * scored by OSIRIS; nothing here is chosen or scored by us: the rows are every
 * Wikidata item that is an instance of factory (Q83405) or of one of its
 * subclasses (brewery, foundry, steel mill, assembly plant, textile factory,
 * mint, cement plant, ...) and carries a coordinate (P625).
 *
 * WHY THREE CLASSES ARE SUBTRACTED. Shipyards (Q190928), oil refineries
 * (Q12353044) and semiconductor fabs (Q4168959) sit under factory too, and
 * each already has its own row (WD_SHIPYARDS, WD_OIL_REFINERIES,
 * WD_SEMICONDUCTOR_FABS in hp3b19_reference.c) in the same layer. MINUS keeps
 * an item in exactly one of those sources, so the layer draws it once.
 *
 * PAGING. 15,527 items measured 2026-12-09 (COUNT over the same inner
 * selection). The query orders the items by IRI inside a named subquery and
 * reads them 2,500 at a time through {offset}: one 5,000-item page took
 * 56.8 s against WDQS's 60 s execution limit, 2,500 stays well under it.
 * The walk ends on the first empty page.
 *
 * WHAT A ROW SAYS. Operator (P137), owner (P127), products (P1056), industry
 * (P452), inception (P571) and dissolution (P576) as Wikidata states them —
 * a dissolved factory stays a row and says so in `dissolved`. Multi-valued
 * properties are joined with "; " (GROUP_CONCAT), one row per item. Supplier
 * to customer links are NOT here: Wikidata has no supplier/customer property
 * (property-label search, 2026-12-09: only P5995 "kit supplier", sportswear).
 */
#include "lib/hpengine.h"

static const hp_source HP_WORLD_SUPPLY[] = {
  { .id = "WD_FACTORIES", .name = "Wikidata — factories and production plants",
    .name_ja = "Wikidata 工場・生産拠点",
    .category = "industry", .portal = "https://www.wikidata.org",
    .record_type = "production-facility",
    .tags = "\"supply-chain\",\"industry\",\"factory\",\"wikidata\",\"geo\"",
    .mode = HP_JSON, .want = HP_ANY, .free_tier = 1,
    .url =
      "https://query.wikidata.org/sparql?query=SELECT%20%3Fitem%20%28SAMPLE%28%3Fil%29%20AS%20%3FitemLabel%29%20%28GROUP_CONCAT%28DISTINCT%20%3Fkl%3B%20separator%3D%22%3B%20%22%29%20AS%20%3FclassLabel%29%20%28GROUP_CONCAT%28DISTINCT%20%3Fcl%3B%20separator%3D%22%3B%20%22%29%20AS%20%3FcountryLabel%29%20%28SAMPLE%28%3Fla%29%20AS%20%3Flat%29%20%28SAMPLE%28%3Flo%29%20AS%20%3Flon%29%20%28GROUP_CONCAT%28DISTINCT%20%3Fol%3B%20separator%3D%22%3B%20%22%29%20AS%20%3FoperatorLabel%29%20%28GROUP_CONCAT%28DISTINCT%20%3Fwl%3B%20separator%3D%22%3B%20%22%29%20AS%20%3FownerLabel%29%20%28GROUP_CONCAT%28DISTINCT%20%3Fpl%3B%20separator%3D%22%3B%20%22%29%20AS%20%3FproductLabel%29%20%28GROUP_CONCAT%28DISTINCT%20%3Fnl%3B%20separator%3D%22%3B%20%22%29%20AS%20%3FindustryLabel%29%20%28MIN%28%3Finc%29%20AS%20%3Finception%29%20%28MIN%28%3Fdis%29%20AS%20%3Fdissolved%29%0A"
      "WITH%20%7B%20SELECT%20DISTINCT%20%3Fitem%20WHERE%20%7B%0A"
      "%20%20%20%20%3Fitem%20wdt%3AP31/wdt%3AP279%2A%20wd%3AQ83405%20%3B%20wdt%3AP625%20%3Fany%20.%0A"
      "%20%20%20%20MINUS%20%7B%20%3Fitem%20wdt%3AP31/wdt%3AP279%2A%20wd%3AQ190928%20%7D%0A"
      "%20%20%20%20MINUS%20%7B%20%3Fitem%20wdt%3AP31/wdt%3AP279%2A%20wd%3AQ12353044%20%7D%0A"
      "%20%20%20%20MINUS%20%7B%20%3Fitem%20wdt%3AP31/wdt%3AP279%2A%20wd%3AQ4168959%20%7D%0A"
      "%20%20%7D%20ORDER%20BY%20%3Fitem%20LIMIT%202500%20OFFSET%20{offset}%20%7D%20AS%20%25items%0A"
      "WHERE%20%7B%0A"
      "%20%20INCLUDE%20%25items%20.%0A"
      "%20%20%3Fitem%20wdt%3AP625%20%3Fc%20.%20BIND%28geof%3Alatitude%28%3Fc%29%20AS%20%3Fla%29%20BIND%28geof%3Alongitude%28%3Fc%29%20AS%20%3Flo%29%0A"
      "%20%20OPTIONAL%20%7B%20%3Fitem%20rdfs%3Alabel%20%3Fil%20.%20FILTER%28LANG%28%3Fil%29%20%3D%20%22en%22%29%20%7D%0A"
      "%20%20OPTIONAL%20%7B%20%3Fitem%20wdt%3AP31%20%3Fk%20.%20%3Fk%20rdfs%3Alabel%20%3Fkl%20.%20FILTER%28LANG%28%3Fkl%29%20%3D%20%22en%22%29%20%7D%0A"
      "%20%20OPTIONAL%20%7B%20%3Fitem%20wdt%3AP17%20%3Fcc%20.%20%3Fcc%20rdfs%3Alabel%20%3Fcl%20.%20FILTER%28LANG%28%3Fcl%29%20%3D%20%22en%22%29%20%7D%0A"
      "%20%20OPTIONAL%20%7B%20%3Fitem%20wdt%3AP137%20%3Fo%20.%20%3Fo%20rdfs%3Alabel%20%3Fol%20.%20FILTER%28LANG%28%3Fol%29%20%3D%20%22en%22%29%20%7D%0A"
      "%20%20OPTIONAL%20%7B%20%3Fitem%20wdt%3AP127%20%3Fw%20.%20%3Fw%20rdfs%3Alabel%20%3Fwl%20.%20FILTER%28LANG%28%3Fwl%29%20%3D%20%22en%22%29%20%7D%0A"
      "%20%20OPTIONAL%20%7B%20%3Fitem%20wdt%3AP1056%20%3Fp%20.%20%3Fp%20rdfs%3Alabel%20%3Fpl%20.%20FILTER%28LANG%28%3Fpl%29%20%3D%20%22en%22%29%20%7D%0A"
      "%20%20OPTIONAL%20%7B%20%3Fitem%20wdt%3AP452%20%3Fn%20.%20%3Fn%20rdfs%3Alabel%20%3Fnl%20.%20FILTER%28LANG%28%3Fnl%29%20%3D%20%22en%22%29%20%7D%0A"
      "%20%20OPTIONAL%20%7B%20%3Fitem%20wdt%3AP571%20%3Finc%20%7D%0A"
      "%20%20OPTIONAL%20%7B%20%3Fitem%20wdt%3AP576%20%3Fdis%20%7D%0A"
      "%7D%20GROUP%20BY%20%3Fitem%20ORDER%20BY%20%3Fitem&format=json",
    .array_path = "results.bindings",
    .id_keys = "item.value",
    .title_keys = "itemLabel.value,item.value",
    .lat_key = "lat.value",
    .lon_key = "lon.value",
    .page_size = 2500,
    .timeout_ms = 90000, /* a 2,500-item page answers in ~30 s; WDQS stops at 60 s */
    .interval = 86400,
    .description = "Every Wikidata factory (Q83405 and its subclasses: foundries, "
      "steel mills, assembly plants, breweries, textile and paper mills, cement "
      "and chemical plants, ...) that has a coordinate, with its operator, "
      "owner, products, industry, inception and dissolution date as Wikidata "
      "states them. Shipyards, oil refineries and semiconductor fabs are left "
      "to their own WD_* rows. Read in pages of 2,500 to exhaustion (15,527 "
      "items on 2026-12-09)." },
};

HP_REGISTER_TABLE(HP_WORLD_SUPPLY)
