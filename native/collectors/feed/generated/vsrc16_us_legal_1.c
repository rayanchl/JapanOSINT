/* Verified-live us_legal sources (60), part 1.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"
#include "_vjson_idkeys.inc"

VRSS(uk_caselaw_tna_akomantoso_detail, "uk-caselaw-tna-akomantoso-detail", "Find Case Law (TNA) - judgment feed with Akoma Ntoso XML detail hop", "Find Case Law (TNA) - judgment feed with Akoma Ntoso XML detail hop",
  "us_legal", "legal",
  "https://caselaw.nationalarchives.gov.uk/atom.xml?query=&order=-date",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\",\"detail-hop\"]", 43200,
  "National Archives Find Case Law, 8,124 pages of judgments. Each entry: document id (d-uuid), case name, court, date, and alternate links to the HTML page, the PDF on assets.caselaw.nationalarchives.gov.uk, and - the part the tree does not have - the /data.xml Akoma Ntoso representation. That XML carries structured FRBR metadata, neutral citation, court, judges, PARTIES and their counsel, and the fully marked-up judgment body with numbered paragraphs. NOTE: country should read GB.  A per-record detail endpoint was verified for this source; see docs/verified-sources-batch16.md. This collector fetches the list endpoint only.");

VRSS(us_cafc_feed, "us-cafc-feed", "US Court of Appeals for the Federal Circuit — opinions/orders feed", "US Court of Appeals for the Federal Circuit — opinions/orders feed",
  "us_legal", "legal",
  "https://www.cafc.uscourts.gov/feed/",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "100 items: precedential and nonprecedential Federal Circuit opinions and orders with title (case name + appeal number), link to the PDF, dc:creator, pubDate and content. The appellate court for all US patent, trade and government-contract appeals.");

VJSON(us_courtlistener_aba_ratings, "us-courtlistener-aba-ratings", "CourtListener — ABA judicial nominee ratings", "CourtListener — ABA judicial nominee ratings",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/aba-ratings/?person=1213",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "American Bar Association ratings of a judicial nominee: year_rated and rating (Well Qualified / Qualified / Not Qualified), keyed to the person. Detail hop off a person id.");

VJSON(us_courtlistener_courts, "us-courtlistener-courts", "CourtListener court registry", "CourtListener court registry",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/courts/?format=json",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "3,359 courts, keyless: id (the court slug used as a filter everywhere else, e.g. scotus, cand, nysd), full_name, short_name, citation_string, jurisdiction, start/end dates, in_use, has_opinion_scraper, has_oral_argument_scraper, pacer_court_id and pacer_has_rss_feed. Needed to translate a court slug in a search hit into a real court, and to enumerate which courts have live PACER RSS feeds.");

VJSON(us_courtlistener_fd_gifts, "us-courtlistener-fd-gifts", "CourtListener — judge disclosure: gifts received", "CourtListener — judge disclosure: gifts received",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/gifts/?financial_disclosure=30091",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Gifts reported by a federal judge: source (who gave it), description, value, redacted flag, tied to the parent financial_disclosure id and thence to the judge.");

VJSON(us_courtlistener_fd_investments, "us-courtlistener-fd-investments", "CourtListener — judge disclosure: investments / assets", "CourtListener — judge disclosure: investments / assets",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/investments/?financial_disclosure=30091",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Line-item holdings from a judge's financial disclosure: page_number, description of the asset, redacted flag, income_during_reporting_period_code and _type, gross_value_code and _method, transaction_during_reporting_period, transaction_date, transaction_value_code, transaction_gain_code, transaction_partner. This is the conflict-of-interest layer behind a judge.");

VJSON(us_courtlistener_political_affiliations, "us-courtlistener-political-affiliations", "CourtListener — judge political affiliation history", "CourtListener — judge political affiliation history",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/political-affiliations/?person=1213",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Party affiliation records for a judge with political_party, source (ballot/appointer/bar/other), date_start, date_end and granularity. Detail hop off a person id.");

VJSON(us_courtlistener_positions_by_person, "us-courtlistener-positions-by-person", "CourtListener — judicial positions held by a person", "CourtListener — judicial positions held by a person",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/positions/?person=1213",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Every seat a judge has held: position_type, court, organization_name, job_title, date_nominated, date_elected, date_confirmation, date_start, date_termination, termination_reason, how_selected, appointer (link to the appointing person), supervisor, predecessor, voice_vote / votes_yes / votes_no on confirmation, and nested retention_events[]. The appointer field makes this a person->person graph.");

VJSON_KEYED(us_courtlistener_search_dockets_meta, "us-courtlistener-search-dockets-meta", "CourtListener — docket-level search (type=d)", "CourtListener — docket-level search (type=d)",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/search/?q=Purdue%20Pharma&type=d",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Docket-header view: count 11853 for one party name. Fields include assignedTo (judge), assigned_to_id, docketNumber, court_id, caseName, dateFiled, dateTerminated, chapter (bankruptcy), trustee_str, suitNature. Deduplicated per docket, so it is the right entry point for 'every case this company is in'.",
  "docket_id");

VJSON_KEYED(us_courtlistener_search_opinions, "us-courtlistener-search-opinions", "CourtListener — opinion / case-law search", "CourtListener — opinion / case-law search",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/search/?q=test&type=o",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Published opinions across 3,359 courts, count 1,097,566 for one term. Rows carry cluster id, caseName, court, dateFiled, citation strings, judge, status (Published/Unpublished), snippet text and absolute_url. Cursor-paginated.",
  "cluster_id");

VJSON(us_courtlistener_search_oral_argument, "us-courtlistener-search-oral-argument", "CourtListener — oral argument audio search", "CourtListener — oral argument audio search",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/search/?q=antitrust&type=oa",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Oral-argument recordings, count 1624 for one term. Rows give absolute_url to /audio/{id}/, caseName, court, dateArgued, docketNumber, duration and the mp3 local path.");

/* Keyed on docket_id. Type=r rows carry no `id`, so the fallback label keyed
 * them on caseName and folded different dockets together ("Google Inc." is a
 * party in dozens): 400 emitted, 345 stored. Measured 2026-09-15 over 12 cursor
 * pages: 240 rows, 231 docket_ids, 208 caseNames; the 9 repeated docket_ids are
 * the same docket re-served on the next cursor page, differing only in
 * meta.score.bm25 (148.71298 vs 148.7121). */

VJSON(us_courtlistener_search_recap_documents, "us-courtlistener-search-recap-documents", "CourtListener RECAP — docket-entry/document search", "CourtListener RECAP — docket-entry/document search",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/search/?q=fraud&type=rd",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Individual RECAP docket ENTRIES and their PDFs, count 5,056,495 for one term. Each row: absolute_url to /docket/{id}/{entry}/, entry_number, description of the filed paper, short_description, document_number, attachment_number, is_available, filepath_local, page_count, docket_id, court and caseName. Turns a name into the actual filings against it.");

VJSON(us_doj_blog_entries, "us-doj-blog-entries", "US Department of Justice — blog/official statements API", "US Department of Justice — blog/official statements API",
  "us_legal", "legal",
  "https://www.justice.gov/api/v1/blog_entries.json?pagesize=2",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "3,334 DOJ blog posts and official statements with title, body, date, author component, topic[] and url. Policy-level companion to the press-release feed.");

VJSON(us_doj_press_releases, "us-doj-press-releases", "US DOJ — press release API (enforcement announcements)", "US DOJ — press release API (enforcement announcements)",
  "us_legal", "legal",
  "https://www.justice.gov/api/v1/press_releases.json?pagesize=2",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "270,751 records. Per release: title, body (full HTML text), date, uuid, url, teaser, component[] (which DOJ component or US Attorney's Office), topic[] (Health Care Fraud, FCPA, Environmental Crimes, Antitrust…), changed date, attachment. Paged with ?page= and ?pagesize=. The narrative enforcement layer that names defendants, penalties and pleas before structured datasets catch up. metadata.resultset gives count/pagesize/page for honest bounded views.");

VJSON(us_ecfr_agencies, "us-ecfr-agencies", "eCFR — agency registry with CFR references", "eCFR — agency registry with CFR references",
  "us_legal", "legal",
  "https://www.ecfr.gov/api/admin/v1/agencies.json",
  "agencies",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "316 federal agencies: name, short_name, display_name, sortable_name, slug, children[] (sub-agencies), and cfr_references[] giving the exact title/chapter each agency owns. Maps an agency to the regulations it writes.");

VJSON(us_ecfr_ancestry, "us-ecfr-ancestry", "eCFR — ancestry of a CFR node", "eCFR — ancestry of a CFR node",
  "us_legal", "legal",
  "https://www.ecfr.gov/api/versioner/v1/ancestry/{date-7d}/title-40.json?part=63",
  "ancestors",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Given a title plus part/subpart/section, returns the full chain of ancestors (title -> chapter -> subchapter -> part) with identifier, label, label_level, label_description and size. Resolves a bare CFR citation into its regulatory context.");

VJSON(us_ecfr_corrections, "us-ecfr-corrections", "eCFR — official corrections to the CFR", "eCFR — official corrections to the CFR",
  "us_legal", "legal",
  "https://www.ecfr.gov/api/admin/v1/corrections.json?title=40",
  "ecfr_corrections",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Published corrections against a CFR title: id, cfr_references[] with the exact cfr_reference string and full hierarchy, corrective_action text, error_corrected and error_occurred dates, fr_citation, position, display_in_toc, year, last_modified. The errata trail on federal regulation.");

VJSON(us_epa_echo_case_report, "us-epa-echo-case-report", "EPA ECHO — enforcement case detail report", "EPA ECHO — enforcement case detail report",
  "us_legal", "legal",
  "https://echodata.epa.gov/echo/case_rest_services.get_case_report?output=JSON&p_activity_id=275",
  "results.casemilestones",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Full record behind one enforcement case, keyed on ActivityId (NOT case number). Returns ActivityId, CaseNumber, CaseName, CaseType, CaseStatus + date, RegionalDocketNumber, DOJDocketNumber, Lead agency, ReliefSought, EnforcementOutcome, HeadquartersDivision, Branch, ResultVolDisclosure (voluntary self-disclosure), MultiMediaCase flag, EnforcementType, TotalFederalPenalty, TotalStatePenalty, PenaltyCollected, plus defendant/facility linkage, statutes and sections violated, milestones and compliance-action amounts.");

/* Keyed on ALL NINE columns: the file has no id, and MEASURED 2026-11-16 over
   the whole file (2,899 rows, 2,897 distinct whole) the best four-column key
   is 2,896 and reaching 2,897 needs eight of the nine. The key shim REPLACES
   the uid, so the in-page guard's content-hash suffix does not survive it and
   the key has to reach the ceiling on its own — a four-column key measured
   in the engine stored 2,858 of 2,900 (also because the header carried a BOM
   and `Effective Date` resolved on no row; lib/csv.c strips it now). */
VCSV_IDKEYS(us_fed_enforcement_actions_csv, "us-fed-enforcement-actions-csv", "Federal Reserve enforcement actions (full history CSV)", "Federal Reserve enforcement actions (full history CSV)",
  "us_legal", "legal",
  "https://www.federalreserve.gov/supervisionreg/files/enforcementactions.csv",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "455 KB CSV, columns: Effective Date, Termination Date, Individual (the NAMED person barred or fined), Individual Affiliation (their bank and city/state), Banking Organization (for entity actions), Action (Prohibition from Banking, Written Agreement, Cease and Desist, Civil Money Penalty), URL to the press release, Name, Note. Both the institution-level and the named-individual-level enforcement record of the Federal Reserve, in one file, no scraping.",
  "Effective Date+Termination Date+Individual+Individual Affiliation+Banking Organization+Action+URL+Name+Note");

VJSON(us_federalregister_document_detail, "us-federalregister-document-detail", "Federal Register — document detail record", "Federal Register — document detail record",
  "us_legal", "legal",
  "https://www.federalregister.gov/api/v1/documents/2024-01234.json",
  "agencies",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "The full FR document behind a document_number: abstract, action, agencies[], body_html_url, cfr_references, comments_close_on, dates, docket_ids[], document_number, effective_on, excerpts, full_text_xml_url, html_url, json_url, page ranges, pdf_url, president, publication_date, raw_text_url, regulation_id_numbers (RINs), regulations_dot_gov_info, significant, signing_date, subtype, title, topics[], type. The tree has the LIST endpoint but not this detail hop.");

/* Keyed on document_number. The rows carry no `id`, so the fallback keyed them
 * on title, and executive orders reuse titles ("Adjusting Certain Delegations
 * Under the Defense Production Act", "Continuing the Suspension of Duty-Free De
 * Minimis Treatment for All Countries"): 100 emitted, 99 stored. per_page=5 also
 * read 100 of 1,563 at the page ceiling. Measured 2026-09-15: per_page=1000
 * following next_page_url returns all 1,563, 1,563 distinct document_numbers. */

VJSON(us_federalregister_public_inspection_detail, "us-federalregister-public-inspection-detail", "Federal Register — public inspection document detail", "Federal Register — public inspection document detail",
  "us_legal", "legal",
  "https://www.federalregister.gov/api/v1/public-inspection-documents/2026-15000.json",
  "agencies",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "One on-deposit document: agencies[] with raw_name/name/id/url/json_url, document_number, editorial_note, filed_at, filing_type, html_url, pdf_url, publication_date, raw_text_url, title, toc_subject, type. Detail hop from the public-inspection list.");

VJSON(us_federalregister_suggested_searches, "us-federalregister-suggested-searches", "Federal Register — curated search definitions", "Federal Register — curated search definitions",
  "us_legal", "legal",
  "https://www.federalregister.gov/api/v1/suggested_searches?conditions%5Bsections%5D=environment",
  "environment",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "FR's own editor-curated topic searches per section (environment, money, world, science-and-technology, business-and-industry, health-and-public-welfare): slug, title, description and the exact search conditions to replay. Ready-made high-signal queries.");

/* THE LEGISTAR MATTER ROWS, RE-SIZED AND RE-ORDERED (2026-11-07).
 *
 * Each read `$top=2&$orderby=MatterLastModifiedUtc desc` — the authoring
 * probe's page size, shipped: 2 x the 20-page ceiling = 40 matters a run, and
 * ordered on a field an EDIT moves, so a matter amended mid-walk shifts every
 * later page. Nashville's row below already carried the measured fix
 * ($top=1000&$orderby=MatterId, 8,439 of 8,439 in 9 pages). Applied per
 * client from each client's own size, measured the same day by bisecting
 * `$skip` on `$orderby=MatterId` (one-row requests): Legistar caps `$top` at
 * 1000 (2000 is HTTP 400 naming the limit), `$orderby=Frobnicate` is HTTP 400
 * naming the property (so the server reads the sort), and MatterId asc/desc
 * answer opposite ends (1,2,3 / 10730,10729,10727 on Baltimore).
 *
 *   ≤ 20 pages of 1000 — read COMPLETE, ascending: sacramento 8,809,
 *     baltimore 9,591, miamidade 107.
 *   > 20,000 — MatterId DESCENDING: the newest 20,000 matters by id, a
 *     window rather than a frozen oldest slice, and a new matter landing at
 *     the head can only REPEAT one record across a page boundary, never skip
 *     one (an insert shifts records down, onto the page about to be read).
 *     austintexas 21,043, kingcounty 23,456, pittsburgh 31,969, oakland
 *     33,112, sfgov 33,880, boston 37,954, stpaul 40,863, denver 51,428,
 *     milwaukee 62,843, columbus 115,652. The remainder is disclosed by the
 *     walk's full-last-page notice; VJSON cannot declare page_resume, so a
 *     complete read of these needs an hp row with a cycle.
 *
 * us-legistar-sfgov-matters also moves from VJSON to VJSON_KEYED on MatterId,
 * as its siblings carry: 1,000 MatterIds distinct of 1,000 and MatterTitle
 * only 992, so the title-hash fallback would fold distinct matters. Its uids
 * change with the key (old rows: tools/cleanup_stale_uids.py territory). */
VJSON_KEYED(us_legistar_austin_matters, "us-legistar-austin-matters", "Legistar — Austin, TX City Council legislation", "Legistar — Austin, TX City Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/austintexas/matters?$top=1000&$orderby=MatterId%20desc",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Austin City Council items (MatterFile '26-2183' style) with full Legistar matter fields and the sponsors/histories/attachments/versions sub-resources off MatterId.",
  "MatterId");

VJSON_KEYED(us_legistar_baltimore_matters, "us-legistar-baltimore-matters", "Legistar — Baltimore City Council legislation", "Legistar — Baltimore City Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/baltimore/matters?$top=1000&$orderby=MatterId",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Baltimore City Council legislation (MatterFile '25-0093') with full Legistar matter metadata and the four MatterId sub-resource hops.",
  "MatterId");

VJSON_KEYED(us_legistar_boston_matters, "us-legistar-boston-matters", "Legistar — Boston City Council legislation", "Legistar — Boston City Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/boston/matters?$top=1000&$orderby=MatterId%20desc",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Boston City Council dockets in the Legistar schema: MatterId, MatterFile (e.g. '2026-0932'), MatterName, MatterTitle, MatterTypeName, MatterStatusName, sponsoring body and lifecycle dates. Same four detail hops off MatterId.",
  "MatterId");

VJSON_KEYED(us_legistar_columbus_matters, "us-legistar-columbus-matters", "Legistar — Columbus, OH City Council legislation", "Legistar — Columbus, OH City Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/columbus/matters?$top=1000&$orderby=MatterId%20desc",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Columbus City Council ordinances (MatterFile '1023-2026') in the Legistar schema with the four MatterId detail sub-resources.",
  "MatterId");

VJSON_KEYED(us_legistar_denver_matters, "us-legistar-denver-matters", "Legistar — Denver City Council legislation", "Legistar — Denver City Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/denver/matters?$top=1000&$orderby=MatterId%20desc",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Denver City Council bills and resolutions in the Legistar schema (MatterFile '26-1168'), with the standard MatterId detail hops to sponsors, action histories with votes, attachments and versions.",
  "MatterId");

VJSON_KEYED(us_legistar_kingcounty_matters, "us-legistar-kingcounty-matters", "Legistar — King County, WA Council legislation", "Legistar — King County, WA Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/kingcounty/matters?$top=1000&$orderby=MatterId%20desc",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "King County Council ordinances and motions (MatterFile '2026-0223') in the Legistar schema, with sponsors/histories/attachments/versions available off MatterId.",
  "MatterId");

VJSON_KEYED(us_legistar_miamidade_matters, "us-legistar-miamidade-matters", "Legistar — Miami-Dade County Commission legislation", "Legistar — Miami-Dade County Commission legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/miamidade/matters?$top=1000&$orderby=MatterId",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Miami-Dade County Commission items (MatterFile '161058') with full Legistar matter fields and the MatterId detail hops.",
  "MatterId");

VJSON_KEYED(us_legistar_milwaukee_matters, "us-legistar-milwaukee-matters", "Legistar — Milwaukee Common Council legislation", "Legistar — Milwaukee Common Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/milwaukee/matters?$top=1000&$orderby=MatterId%20desc",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Milwaukee Common Council files (MatterFile '26085') with full Legistar matter metadata and the sponsors/histories/attachments/versions hops off MatterId.",
  "MatterId");

/* Keyed on MatterId, walked in MatterId order. The rows carry no `id`, and the
 * fallback key folded different matters together: 40 emitted, 24 stored, while
 * the same 20 $skip pages measured 40 distinct MatterIds. $top=2 also read 40
 * of 8,439 at the page ceiling. Measured 2026-09-15: $top=1000&$orderby=MatterId
 * walks all 8,439 in 9 pages, 8,439 distinct MatterIds; ordering on MatterId
 * (not last-modified) keeps a matter edited mid-walk from shifting pages. */
VJSON_IDKEYS(us_legistar_nashville_matters, "us-legistar-nashville-matters", "Legistar — Metro Nashville Council legislation", "Legistar — Metro Nashville Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/nashville/matters?$top=1000&$orderby=MatterId",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Metro Nashville & Davidson County Council resolutions and ordinances (MatterFile 'RS2026-2120') in the Legistar schema with the standard MatterId sub-resources.",
  "MatterId");

VJSON_KEYED(us_legistar_oakland_matters, "us-legistar-oakland-matters", "Legistar — Oakland City Council legislation", "Legistar — Oakland City Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/oakland/matters?$top=1000&$orderby=MatterId%20desc",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Oakland City Council items (MatterFile 'AR2026-001') in the Legistar schema with the four MatterId sub-resources for sponsors, action history, attachments and versions.",
  "MatterId");

VJSON_KEYED(us_legistar_pittsburgh_matters, "us-legistar-pittsburgh-matters", "Legistar — Pittsburgh City Council legislation", "Legistar — Pittsburgh City Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/pittsburgh/matters?$top=1000&$orderby=MatterId%20desc",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Pittsburgh City Council files (MatterFile '2026-0606') in the Legistar schema with the standard MatterId sub-resource hops.",
  "MatterId");

VJSON_KEYED(us_legistar_sacramento_matters, "us-legistar-sacramento-matters", "Legistar — Sacramento City Council legislation", "Legistar — Sacramento City Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/sacramento/matters?$top=1000&$orderby=MatterId",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Sacramento City Council items (MatterFile '2026-01427') with full Legistar matter fields and MatterId detail hops to sponsors, histories, attachments and versions.",
  "MatterId");

/* $top=2 was the authoring probe's size (40 a run over 20 pages). Measured
 * 2026-11-07: 83 bodies, 83 distinct BodyId in one $top=1000 page (was 2 x 20 pages = 40); the sort makes the one page deterministic. */
VJSON(us_legistar_seattle_bodies, "us-legistar-seattle-bodies", "Legistar — legislative bodies and committees", "Legistar — legislative bodies and committees",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/seattle/bodies?$top=1000&$orderby=BodyId",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Council, committees, boards and commissions: BodyId, BodyGuid, BodyName, BodyTypeId/Name, BodyMeetFlag, BodyActiveFlag, BodyDescription, BodyContactNameId, BodyLastModifiedUtc. The org chart above matters and events.");

VJSON(us_legistar_seattle_matter_attachments, "us-legistar-seattle-matter-attachments", "Legistar — documents attached to a matter", "Legistar — documents attached to a matter",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/seattle/matters/17258/attachments",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "The actual filed documents: MatterAttachmentId, MatterAttachmentName (e.g. 'Att A – CIP Project Additions'), MatterAttachmentHyperlink (direct download on legistar2.granicus.com), MatterAttachmentFileName, MatterAttachmentBinary flag, MatterAttachmentIsSupportingDocument, MatterAttachmentShowOnInternetPage, MatterAttachmentLastModifiedUtc. Terminal document hop.");

VJSON(us_legistar_seattle_matter_histories, "us-legistar-seattle-matter-histories", "Legistar — action history of a matter (with votes)", "Legistar — action history of a matter (with votes)",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/seattle/matters/17258/histories",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Every procedural action on a municipal bill: MatterHistoryId, MatterHistoryEventId (links to the meeting), MatterHistoryActionDate, MatterHistoryActionName, MatterHistoryActionText, MatterHistoryPassedFlag, MatterHistoryAgendaSequence/MinutesSequence, MatterHistoryVoteId, MatterHistoryTally and MatterHistoryMoverId/SeconderId. Bill -> committee action -> named vote.");

VJSON(us_legistar_seattle_matter_sponsors, "us-legistar-seattle-matter-sponsors", "Legistar — sponsors behind a matter", "Legistar — sponsors behind a matter",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/seattle/matters/17258/sponsors",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Who put the legislation forward: MatterSponsorId, MatterSponsorGuid, MatterSponsorMatterId, MatterSponsorMatterVersion, MatterSponsorNameId (the person id), MatterSponsorBodyId, MatterSponsorName, MatterSponsorSequence, MatterSponsorLastModifiedUtc. Legislation -> people hop.");

VJSON(us_legistar_seattle_matter_versions, "us-legistar-seattle-matter-versions", "Legistar — amendment versions of a matter", "Legistar — amendment versions of a matter",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/seattle/matters/17258/versions",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Key/Value pairs mapping each internal text id to its version number ([{\"Key\":\"18624\",\"Value\":\"1\"},...]), letting you retrieve every successive draft of an ordinance and diff what changed between readings.");

/* $top=2 was the authoring probe's size (40 a run over 20 pages). Measured
 * 2026-11-07: 630 persons, 630 distinct PersonId in one $top=1000 page (was 40); the sort makes the one page deterministic. */
VJSON_KEYED(us_legistar_seattle_persons, "us-legistar-seattle-persons", "Legistar — council members and filers", "Legistar — council members and filers",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/seattle/persons?$top=1000&$orderby=PersonId",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Person registry for the jurisdiction: PersonId, PersonGuid, PersonFirstName/LastName/FullName, PersonActiveFlag, PersonCanViewFlag, PersonEmail, PersonWWW, PersonPhone, PersonAddress1/City1/State1/Zip1, PersonLastModifiedUtc. PersonId joins to MatterSponsorNameId and to vote records.",
  "PersonId");

VJSON_KEYED(us_legistar_sfgov_matters, "us-legistar-sfgov-matters", "Legistar — San Francisco Board of Supervisors legislation", "Legistar — San Francisco Board of Supervisors legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/sfgov/matters?$top=1000&$orderby=MatterId%20desc",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Same Legistar schema as Seattle for the San Francisco Board of Supervisors: MatterId, MatterFile, MatterName, MatterTitle, type, status, body, intro/agenda/passed/enactment dates. Supports the identical /matters/{MatterId}/sponsors|histories|attachments|versions detail hops.",
  "MatterId");

VJSON_KEYED(us_legistar_stpaul_matters, "us-legistar-stpaul-matters", "Legistar — Saint Paul, MN City Council legislation", "Legistar — Saint Paul, MN City Council legislation",
  "us_legal", "legal",
  "https://webapi.legistar.com/v1/stpaul/matters?$top=1000&$orderby=MatterId%20desc",
  "",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\"]", 43200,
  "Saint Paul City Council ordinances and resolutions (MatterFile 'Ord 26-35') with full Legistar matter metadata and the MatterId detail hops.",
  "MatterId");

VJSON(us_courtlistener_search_people, "us-courtlistener-search-people", "CourtListener — judge search (type=p)", "CourtListener — judge search (type=p)",
  "us_legal", "legal",
  "https://www.courtlistener.com/api/rest/v4/search/?q=Roberts&type=p",
  "results",
  "en", "[\"us\",\"legal\",\"batch16\",\"high-penetrancy\",\"detail-hop\"]", 43200,
  "Federal and state judges, count 664 for one surname. Rows carry id, name_full, absolute_url, court list, appointer, selection_method, aba_rating array, political_affiliation, school, date_start/date_termination. The id feeds every judge detail hop below.  A per-record detail endpoint was verified for this source; see docs/verified-sources-batch16.md. This collector fetches the list endpoint only.");
