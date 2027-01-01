/* core/source_family.c — see source_family.h. The family TABLE lives here;
 * the fan-out run() and the registrations are in
 * collectors/sources/platform_families.c. */
#include "source_family.h"
#include "../lib/hpengine.h"

#include <fnmatch.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Patterns were measured against `japanosint --list-pivots` on 2026-12-06;
 * the member counts in the comments are that day's, for orientation only —
 * membership is recomputed from the registry on every start. A family's
 * description says what the PLATFORM answers, in the members' own terms
 * (their descriptions were read for it); it names no member it does not
 * fan out to. */

/* ── fused twins (2026-12-07) ─────────────────────────────────────────────
 * Measured with `--list-pivots`: hpengine rows with the same method and the
 * same URL template once the entity token and parameter order are
 * normalised. Each pair below was authored twice, in hp3_netintel.c and
 * hp_netintel_deep.c, reading different parts of one RIPEstat answer; the CVR
 * three read one cvrapi.dk answer three ways. A fused run runs its members
 * one after another through one per-run response memo (core/httpclient.h,
 * http_memo_new), so the endpoint is fetched ONCE and every twin reads that
 * answer — measured 2026-12-08 on 193.0.6.139: 2 members, 1 request, the same
 * 15 records as two separate fetches. Not fused: USASPENDING_AWARDS and
 * USASPENDING_SUBAWARDS share a URL but POST different queries. */
#define TWINS(...) ((const char *const[]){ __VA_ARGS__, NULL })
static const source_family FAMILIES[] = {
  { .id = "WEKO3_REPOSITORIES", .platform = "weko3",
    .name = "Japanese institutional repositories (WEKO3 / JAIRO Cloud)",
    .name_ja = "機関リポジトリ横断検索（WEKO3 / JAIRO Cloud）",
    .category = "culture",
    .pattern = "*/api/records/[?]q={q}*",                       /* 230 */
    .accepts = "person,company,text",
    .index = SF_INDEX_CINII_IRDB, .workers = 8,
    .description = "Searches the institutional repositories of Japanese "
      "universities and research institutes that run WEKO3 on NII's JAIRO "
      "Cloud, by a person's name or any term: theses, dissertations, "
      "bulletin articles, reports and datasets, each with title, every "
      "creator with affiliation, publisher, handle/DOI and file URL. Asks "
      "CiNii Research's IRDB index first: when it holds nothing for the name "
      "no repository is asked; when every record it holds is in a known "
      "repository only those are asked; otherwise every repository is." },

  { .id = "DSPACE_REPOSITORIES", .platform = "dspace7",
    .name = "University and research repositories on DSpace 7",
    .category = "culture",
    .pattern = "*/api/discover/search/objects[?]query={q}*",    /* 23; +83 batch 95 */
    .accepts = "person,company,text",
    .description = "Searches university and research repositories that run "
      "DSpace 7 — in Kenya, South Africa, Ghana and other African countries, "
      "and (batch 95) in Europe, North America and Asia, Cambridge, Utrecht, "
      "KU Leuven, NTU and CGIAR among them — by a person's name or any term: "
      "theses, articles and reports with title, authors, date and handle." },

  { .id = "CKAN_PORTALS", .platform = "ckan",
    .name = "Open-data portals on CKAN (dataset search)",
    .category = "government",
    .pattern = "*/api/3/action/package_search[?]q={q}*",       /* 46 */
    .accepts = "company,place,text",
    .description = "Searches the dataset catalogues of national, regional "
      "and city open-data portals that run CKAN (Japan's e-Gov and several "
      "prefectures and cities among them) by any term: each matching "
      "dataset with title, publishing organisation, licence, dates and "
      "resource URLs." },

  { .id = "FDSN_STATION_AVAILABILITY", .platform = "fdsnws",
    .name = "Seismic waveform availability by station (FDSN data centres)",
    .category = "seismic",
    .pattern = "*/fdsnws/availability/1/extent[?]sta={qU}*",   /* 12 */
    .accepts = "text",
    .description = "Asks the FDSN data centres for the waveform data they "
      "hold for a seismic station code: network, station, channel and the "
      "time span available at each centre." },

  { .id = "EIDA_WFCATALOG", .platform = "eidaws",
    .name = "EIDA waveform quality catalogue by station",
    .category = "seismic",
    .pattern = "*/eidaws/wfcatalog/1/query[?]station={qU}*",   /* 13 */
    .accepts = "text",
    .description = "Asks the EIDA nodes' WFCatalog for a seismic station "
      "code: daily waveform quality metrics (gaps, overlaps, availability) "
      "per channel for the last days." },

  { .id = "MASTODON_TAG_TIMELINES", .platform = "mastodon",
    .name = "Hashtag timelines on Mastodon servers",
    .category = "social",
    /* `{q*}`: batch 95's rows bind the tag as {qn} (spaces removed) */
    .pattern = "*/api/v1/timelines/tag/{q*}*",                 /* 6; +146 batch 95 */
    .accepts = "text",
    .description = "Reads the public hashtag timeline for a tag on Mastodon "
      "servers — the Japanese instances (mstdn.jp, pawoo.net, fedibird.com "
      "and others) and, since batch 95, the large general and regional "
      "servers worldwide (mastodon.social among them): each post with "
      "author, time, text, media and link, local and federated." },

  { .id = "WIKIMEDIA_JA_SEARCH", .platform = "mediawiki",
    .name = "Full-text search across Wikimedia projects (Wikipedia editions, Japanese projects)",
    .category = "culture",
    .pattern = "*/api.php[?]action=query&list=search&srsearch={q}*",  /* 6; +93 batch 95 */
    .accepts = "person,company,place,text",
    .description = "Full-text search by any term of the Japanese Wikisource, "
      "Wikinews, Wiktionary, Wikivoyage and Wikiquote and, since batch 95, "
      "of the Wikipedia language editions (French, German, Spanish, Chinese, "
      "Korean, Russian, Arabic and some ninety more): each matching page "
      "with title, snippet, size and timestamp." },

  { .id = "AT_RIS_SEARCH", .platform = "ris",
    .name = "Austrian legal information system (RIS) search",
    .category = "government",
    .pattern = "data.bka.gv.at/ris/api/v2.6/*[?]Applikation=*",  /* 18 */
    .accepts = "company,text",
    .description = "Searches Austria's Rechtsinformationssystem by any term "
      "across its applications — court decisions (constitutional, "
      "administrative, federal administrative, regional courts and others), "
      "federal and state gazettes and consolidated law." },

  { .id = "RIPEDB_ROUTES_BY_ORIGIN", .platform = "ripedb",
    .name = "Route objects by origin AS (RIPE DB and mirrored registries)",
    .category = "cyber",
    .pattern = "rest.db.ripe.net/search.json[?]query-string=AS{qd}&inverse-attribute=origin&*",
    .accepts = "domain_ip",
    .description = "Lists the route and route6 objects whose origin is an "
      "AS number, in the RIPE database and the registries it mirrors "
      "(APNIC, ARIN, RADB)." },

  { .id = "RIPEDB_AUTNUM_GRS", .platform = "ripedb",
    .name = "aut-num object by AS number (mirrored RIR databases)",
    .category = "cyber",
    .pattern = "rest.db.ripe.net/search.json[?]query-string=AS{qd}&source=*",
    .accepts = "domain_ip",
    .description = "Reads the aut-num object for an AS number from the RIR "
      "databases the RIPE database mirrors (APNIC, ARIN, LACNIC, AFRINIC): "
      "holder, contacts and routing policy." },

  { .id = "GBIZINFO_BY_NAME", .platform = "gbizinfo",
    .name = "gBizINFO corporate records by company name",
    .name_ja = "gBizINFO 法人情報（法人名検索）",
    .category = "government",
    .pattern = "info.gbiz.go.jp/hojin/v1/hojin[?]name={q}*",   /* 6 */
    .accepts = "company,text",
    .description = "Looks a company up by name in METI's gBizINFO and reads "
      "every facet the API publishes for each match: the corporate record, "
      "subsidies, procurement, certifications, patents and financials." },

  { .id = "KR_LAW_SEARCH", .platform = "lawgokr",
    .name = "Korean law information search (law.go.kr)",
    .category = "government",
    .pattern = "*law.go.kr/DRF/lawSearch.do[?]*query={q}*",    /* 5 */
    .accepts = "text",
    .description = "Searches the Korean Ministry of Government Legislation's "
      "open API by any term across administrative rules, their annexes, "
      "legal terms and old/new comparison tables. Needs the law.go.kr OC "
      "key the members declare." },

  /* ── batch 95 (2026-12-22): multi-tenant platforms the batch added one row
   * per tenant. Patterns measured against the batch 95 manifests and the
   * base tree's `--list-pivots`; member counts are batch 95 + tree. A
   * platform whose rows a family does NOT gather, and why, is listed in
   * native/collectors/OSINT_SOURCES_BATCH_95_PUBLIC_RECORDS.md. ── */
  { .id = "WORDPRESS_SITE_SEARCH", .platform = "wordpress",
    .name = "Site search on WordPress sites (local governments, police, legal bodies)",
    .category = "government",
    .pattern = "*/wp-json/wp/v2/posts[?]search={q}*",            /* 262 */
    .accepts = "text",
    .description = "Searches the posts of WordPress sites with the sites' "
      "own REST search (search=, title and content) — US city, county and "
      "sheriff sites, Canada's Bolo most-wanted programme, Southern European "
      "and UK legal bodies: each matching post with id, date, link, title, "
      "excerpt and full content." },

  { .id = "MEDIAWIKI_USER_CONTRIBS", .platform = "mediawiki",
    .name = "Edit history of a wiki account (Wikimedia and other MediaWiki wikis)",
    .category = "social",
    .pattern = "*api.php[?]action=query&list=usercontribs&ucuser={q}*",  /* 206 */
    .accepts = "text",
    .description = "Every edit a named account made on a MediaWiki wiki — "
      "Wikipedia editions, Commons, Wikidata and the other Wikimedia "
      "projects, and independent wikis — newest first: page title, revision "
      "id, timestamp, edit summary and size change. The entity is a wiki "
      "user name." },

  { .id = "MASTODON_ACCOUNTS", .platform = "mastodon",
    .name = "Account search on Mastodon servers",
    .category = "social",
    /* 163; the +1, MASTODON_ACCOUNT_SEARCH (mastodon.social), is a named
     * member of the hosted SOCIAL_USERNAME since 2026-12-23 */
    .pattern = "*/api/v2/search[?]q={q}&type=accounts*",
    .accepts = "person,text",
    .description = "Accounts a Mastodon server knows (its own users and "
      "remote accounts it has seen) whose name or handle matches the entity: "
      "acct, display name, bio, profile fields, creation date and counts. "
      "Unauthenticated search, one page of up to 40 a server." },

  { .id = "MASTODON_USER_FEEDS", .platform = "mastodon",
    .name = "Public RSS of a local account on Mastodon servers",
    .category = "social",
    .pattern = "*/@{qn}.rss",                                    /* 154 */
    .accepts = "text",
    .description = "The public RSS feed a Mastodon server publishes for the "
      "local account whose username is the entity: its newest public posts "
      "with text, media, date and permalink. A username the server does not "
      "hold answers 404, so a hit is also proof the account exists there." },

  { .id = "PIXELFED_USER_FEEDS", .platform = "pixelfed",
    .name = "Public Atom feed of a local account on Pixelfed servers",
    .category = "social",
    .pattern = "*/users/{qn}.atom",                              /* 8 */
    .accepts = "text",
    .description = "The public Atom feed a Pixelfed server publishes for the "
      "local account whose username is the entity: its newest public posts "
      "with text, media, date and permalink; an unknown username answers "
      "404." },

  { .id = "MISSKEY_USER_SEARCH", .platform = "misskey",
    .name = "User search on Misskey servers (and Sharkey, Iceshrimp forks)",
    .category = "social",
    .pattern = "*/api/users/search",                             /* 127 */
    .accepts = "person,text",
    .description = "Accounts a Misskey-family server knows (local and "
      "remote) whose username or display name matches the entity: id, "
      "username, host, name, avatar and badges." },

  { .id = "MISSKEY_NOTE_SEARCH", .platform = "misskey",
    .name = "Note search on Misskey servers",
    .category = "social",
    .pattern = "*/api/notes/search",                             /* 47 */
    .accepts = "text",
    .description = "Full-text search of the notes a Misskey-family server "
      "holds (its own and federated ones) for the entity: text, date, author "
      "and counts, newest first. Answered only where the server lets "
      "anonymous visitors search." },

  { .id = "DISCOURSE_FORUM_SEARCH", .platform = "discourse",
    .name = "Post search on Discourse forums",
    .category = "social",
    .pattern = "*/search.json[?]q={q}",                          /* 72 */
    /* a forum at a host's root: ProPublica's .../api/v2/search.json?q={q}
     * has the same tail and is not Discourse */
    .exclude = "*/*/search.json*",
    .accepts = "text",
    .description = "Posts on Discourse forums (OpenStreetMap, privacy, "
      "open-source and technical communities) matching the entity: post id, "
      "username, date, blurb, likes and the topic it belongs to." },

  { .id = "DISCOURSE_USER_PROFILES", .platform = "discourse",
    .name = "Account profile on Discourse forums",
    .category = "social",
    .pattern = "*/u/{qn}.json",                                  /* 64 */
    .accepts = "text",
    .description = "Whether a Discourse forum has an account with the given "
      "username, and its public profile: name, title, trust level, creation "
      "and last-seen dates, badges, website, location and bio where filled "
      "in. An unknown username answers 404." },

  { .id = "GITLAB_INSTANCE_USERS", .platform = "gitlab",
    .name = "Exact-username lookup on GitLab instances",
    .category = "social",
    .pattern = "*/api/v4/users[?]username={qn}*",                /* 67 + 1 */
    .accepts = "text",
    .description = "Exact-username lookup on gitlab.com and self-hosted "
      "GitLab instances (Debian Salsa, GNOME, freedesktop, KDE and others): "
      "numeric id, username, display name, state, avatar, profile link and "
      "the public e-mail where the holder published one." },

  { .id = "GITEA_FORGE_USERS", .platform = "gitea",
    .name = "User search on Gitea and Forgejo forges",
    .category = "social",
    .pattern = "*/api/v1/users/search[?]q={q}*",                 /* 31 + 1 */
    .accepts = "person,text",
    .description = "User search on public Gitea and Forgejo code forges "
      "(Codeberg, gitea.com and others), matched against login and full "
      "name: login, full name, profile link, avatar, location, website, "
      "description, creation date and follower counts." },

  { .id = "PEERTUBE_VIDEO_SEARCH", .platform = "peertube",
    .name = "Video search on PeerTube servers",
    .category = "social",
    .pattern = "*/api/v1/search/videos[?]search={q}*",           /* 50 */
    .accepts = "text",
    .description = "Videos on a PeerTube server whose name, description or "
      "tags match the entity, with channel, account, date and view counts." },

  { .id = "LEMMY_POST_SEARCH", .platform = "lemmy",
    .name = "Post search on Lemmy servers",
    .category = "social",
    .pattern = "*/api/v3/search[?]q={q}&type_=Posts*",           /* 42 */
    .accepts = "text",
    .description = "Posts a Lemmy server holds (its own and federated) whose "
      "title or body matches the entity, newest first, with community, "
      "creator and counts." },

  { .id = "LEMMY_USERS", .platform = "lemmy",
    .name = "Account search on Lemmy servers",
    .category = "social",
    .pattern = "*/api/v3/search[?]q={q}&type_=Users*",           /* 39 + 1 */
    .accepts = "person,text",
    .description = "Accounts a Lemmy server knows whose name matches the "
      "entity: name, display name, actor id, bio, date, ban state and "
      "post/comment counts." },

  { .id = "PIEFED_POST_SEARCH", .platform = "piefed",
    .name = "Post search on PieFed servers",
    .category = "social",
    .pattern = "*/api/alpha/search[?]q={q}&type_=Posts*",        /* 27 */
    .accepts = "text",
    .description = "Posts a PieFed server holds (its own and federated) "
      "whose title or body matches the entity, newest first, with community, "
      "creator and counts." },

  { .id = "PIEFED_USERS", .platform = "piefed",
    .name = "Account search on PieFed servers",
    .category = "social",
    .pattern = "*/api/alpha/search[?]q={q}&type_=Users*",        /* 29 */
    .accepts = "person,text",
    .description = "Accounts a PieFed server knows (local and federated) "
      "whose name matches the entity: user name, actor id, creation date, "
      "ban state and post/comment counts." },

  { .id = "DATAVERSE_REPOSITORIES", .platform = "dataverse",
    .name = "Dataset search on Dataverse installations",
    .category = "culture",
    .pattern = "*/api/search[?]q={q}&type=dataset*",             /* 89 + 1 */
    .accepts = "person,company,text",
    .description = "Datasets deposited in Dataverse installations run by "
      "universities and research bodies (Harvard and some ninety others) "
      "matching a query: DOI or handle, title, description, authors, "
      "subjects, keywords, publisher and publication date." },

  { .id = "INDICO_EVENT_SEARCH", .platform = "indico",
    .name = "Event search on Indico servers (conferences, workshops, seminars)",
    .category = "culture",
    .pattern = "*/search/api/search[?]q={q}&type=event*",        /* 46 */
    .accepts = "person,text",
    .description = "Events on Indico event-management servers of physics "
      "laboratories, universities and agencies matching a query: title, "
      "type, category, dates, venue, the chairpersons and speakers with "
      "affiliations, and the event link." },

  { .id = "INVENIO_RDM_REPOSITORIES", .platform = "inveniordm",
    .name = "Record search on InvenioRDM repositories",
    .category = "culture",
    .pattern = "*/api/records[?]q={q}&*",                        /* 12 + 1 */
    .accepts = "person,company,text",
    .description = "Records in InvenioRDM repositories (Zenodo, CaltechDATA "
      "and others) matching a query: id and DOI, title, creators with "
      "affiliations, resource type, date, description, subjects, rights, "
      "files and the landing page." },

  { .id = "DATAONE_METACAT_SEARCH", .platform = "metacat",
    .name = "Dataset metadata search on DataONE member nodes (Metacat)",
    .category = "culture",
    .pattern = "*/metacat/d1/mn/v2/query/solr/[?]q={q}*",        /* 11 */
    .accepts = "person,text",
    .description = "Public dataset metadata records on DataONE member nodes "
      "that run Metacat (Arctic Data Center and others), through the "
      "DataONE Solr query API: identifier, title, authors, abstract, "
      "keywords, dates, temporal coverage and site." },

  { .id = "BLACKLIGHT_CATALOGUES", .platform = "blacklight",
    .name = "Library and archive catalogues on Blacklight",
    .category = "culture",
    .pattern = "*/catalog.json[?]q={q}*",                        /* 8 */
    .accepts = "person,text",
    .description = "Library and archive catalogues that run Blacklight "
      "(Princeton University Library and others) searched through their JSON "
      "API: each holding with record id, format, title, author, publication "
      "statement, language, subjects and call numbers." },

  { .id = "NODEBB_FORUM_SEARCH", .platform = "nodebb",
    .name = "Post search on NodeBB forums",
    .category = "social",
    .pattern = "*/api/search[?]term={q}&in=titlesposts*",        /* 11 */
    .accepts = "text",
    .description = "Posts on NodeBB forums whose title or body matches the "
      "entity, with content, author, topic, category and timestamp." },

  { .id = "BLOCKSCOUT_EXPLORERS", .platform = "blockscout",
    .name = "Blockscout block explorers (EVM chains): token, address and name search",
    .category = "economy",
    .pattern = "*/api/v2/search[?]q={q}",                        /* 148 */
    .accepts = "company,text",
    .description = "The search of block explorers that run Blockscout, one "
      "per EVM chain (OP Mainnet, Flare, Songbird and some 145 more): a "
      "token name or symbol, an address, a name, a contract label or a "
      "transaction or block hash answers the matching tokens (contract, "
      "symbol, holders), addresses and verified contracts, domains, "
      "transactions and blocks on that chain." },

  { .id = "ZUERCHER_JAIL_ROSTERS", .platform = "zuercher",
    .name = "US county jail rosters on Zuercher portals: search by name",
    .category = "crime",
    .pattern = "*zuercherportal.com/api/portal/inmates/load",    /* 48 */
    .accepts = "person",
    .description = "People in US county jails whose name matches the "
      "entity, through each jail's public Zuercher (CentralSquare) portal "
      "name filter: name, race, sex, date of birth, arrest date, holding "
      "agency, hold reasons (charges, warrants, bonds) and mugshot. A "
      "matching name can take a portal about two minutes to answer." },

  { .id = "VOICES_ASSEMBLY_MINUTES", .platform = "voices",
    .name = "Japanese assembly minutes on VOICES/Web (gijiroku.com)",
    .name_ja = "地方議会会議録検索（VOICES/Web）",
    .category = "government",
    .pattern = "*/cgi/VoiJson.exe[?]*{q}*",                      /* 46 */
    .accepts = "person,text",
    .description = "Searches the verbatim minutes of the Japanese "
      "prefectural and municipal assemblies that host VOICES/Web at "
      "gijiroku.com by a member's or official's name or any term: every "
      "session (定例会, 臨時会, 委員会) whose minutes contain it, its type, "
      "and each sitting and date where the term is spoken." },

  { .id = "DISCUSSNET_ASSEMBLY_MINUTES", .platform = "discussnet",
    .name = "Japanese assembly minutes on DiscussNet Premium (kaigiroku.net)",
    .name_ja = "地方議会会議録検索（DiscussNet Premium）",
    .category = "government",
    .pattern = "*/dnp/search/minute_searches/search[?]tenant_id=*",  /* 549 */
    .accepts = "person,text",
    .description = "Searches the verbatim minutes of the Japanese "
      "assemblies that run DiscussNet Premium (one tenant per assembly at "
      "ssp.kaigiroku.net) by a name or term: every meeting day whose minutes "
      "mention it across every published year, with the council, sitting "
      "and the speaker (member, mayor or official by name and post) of each "
      "hit." },

  { .id = "DISCUSSVISION_ASSEMBLY_VIDEO", .platform = "discussvision",
    .name = "Japanese assembly video index on DiscussVision Smart",
    .name_ja = "地方議会映像検索（DiscussVision Smart）",
    .category = "government",
    .pattern = "*/dvsapi/councilrd/search[?]tenant_id=*",        /* 196 */
    .accepts = "person,text",
    .description = "Searches the assembly-broadcast index of the Japanese "
      "assemblies on DiscussVision Smart (one tenant per assembly at "
      "smart.discussvision.net) by a member's name or a term: every recorded "
      "session whose indexed speeches match, each speech's speaker by name "
      "and post, and the question outline the member filed." },

  { .id = "IBI511_CAMERA_SEARCH", .platform = "ibi511",
    .name = "Canadian 511 traffic-camera tables (IBI 511 platform): search by place or road",
    .category = "transport",
    .pattern = "*/List/GetData/Cameras[?]*",                     /* 9 */
    .accepts = "place,text",
    .description = "Searches the camera tables of the Canadian provincial "
      "and territorial 511 sites that run the IBI 511 platform (Ontario, "
      "Alberta, New Brunswick, Newfoundland and Labrador, Manitoba, "
      "Saskatchewan, Yukon, Nova Scotia, Prince Edward Island) by a word in "
      "a camera's location or roadway: each camera site with agency, "
      "roadway, direction, location, point and image URLs." },

  { .id = "GOVUK_SEARCH_BY_PUBLISHER", .platform = "govuk-search",
    .name = "GOV.UK search, per organisation and per document format",
    .category = "government",
    .pattern = "www.gov.uk/api/search.json[?]q={q}&filter_*",  /* 517 + 75 */
    .accepts = "text",
    .workers = 4,                      /* one host: GOV.UK's search API */
    .description = "Searches GOV.UK's publications for a name or words, "
      "one request per publishing organisation (departments, agencies, "
      "regulators, tribunals, enforcement bodies — some 500) and per "
      "document format (tribunal decisions, enforcement notices, "
      "consultations and others), newest first: each result's title, "
      "description, link, format, organisation and public timestamp. Where "
      "a body announces prosecutions, disqualifications, penalties or "
      "decisions naming a person or company, this is where they are." },

  { .id = "RDAP_DOMAIN_BY_TLD", .platform = "rdap",
    .name = "Domain registration record from the TLD registry's own RDAP server",
    .category = "cyber",
    .pattern = "*/domain/{qh}",                                /* 335 */
    .select = SF_SELECT_SUFFIX,       /* only the server of the domain's TLD */
    .accepts = "domain_ip",
    .description = "Reads the authoritative RDAP domain object for a domain "
      "from the RDAP server of its own top-level domain, as the IANA RDAP "
      "bootstrap registry lists it (country-code and generic registries): "
      "handle, name, status, the sponsoring registrar with its IANA id and "
      "abuse contact, registration, expiry and last-change dates, the "
      "nameservers and the DNSSEC delegation. Only the one server that holds "
      "the domain's TLD is asked." },

  /* Batch 119 (2027-01-01, owner's decision): one publisher, many tables. Each
   * member is one table of Budget Key's public SQL API, asked by exact id or by
   * name; the family puts one entry on the menu instead of thirty. */
  { .id = "IL_BUDGETKEY_RECORDS", .platform = "budgetkey",
    .name = "Israel public records by company, person or term (Budget Key)",
    .category = "commercial",
    .pattern = "next.obudget.org/api/query[?]query=*{qsql}*",      /* 30 */
    .accepts = "company,person,text",
    .workers = 3,                      /* one host: next.obudget.org */
    .description = "Searches the Israeli public registers and spending "
      "tables that Budget Key (obudget.org) publishes, by a registration "
      "number, a company or association name, a person's name or any term, "
      "one request per table: the company, association, partnership, "
      "cooperative and endowment registers, government companies, "
      "GuideStar, state contracts, tenders and supports, officers of public "
      "companies and their nominations, political donations, safety orders, "
      "State Comptroller audits, findings and responses, government "
      "decisions and budget changes. Each hit is the table's whole record." },

  { .id = "IL_OPEN_KNESSET_PEOPLE", .platform = "oknesset",
    .name = "Knesset lobbyists, their clients and faction members (Open Knesset)",
    .category = "government",
    .pattern = "backend.oknesset.org/*{q}*",                        /* 4 */
    .accepts = "person,company,text",
    .workers = 2,                      /* one host: backend.oknesset.org */
    .description = "Searches Open Knesset's copy of the Knesset registers by "
      "a name: registered lobbyists by their own name or by the corporation "
      "they work for, the clients a lobbyist represents, and the members of "
      "a parliamentary faction with their profile." },

  { .id = "RIPESTAT_WHOIS_LOOKUP", .platform = "ripestat",
    .name = "RIPEstat whois (fused)", .category = "cyber",
    .accepts = "domain_ip",
    .member_ids = TWINS("RIPESTAT_WHOIS", "RIPE_WHOIS"),
    .description = "The raw registry objects RIPEstat gathers for an IP, "
      "prefix or AS number from the authoritative RIR: inetnum and "
      "organisation, admin/tech/abuse contacts and maintainers, and the IRR "
      "route objects." },

  { .id = "RIPESTAT_ABUSE_CONTACT_LOOKUP", .platform = "ripestat",
    .name = "RIPEstat abuse contact (fused)", .category = "cyber",
    .accepts = "domain_ip",
    .member_ids = TWINS("RIPESTAT_ABUSE_CONTACT", "RIPE_ABUSE_CONTACT"),
    .description = "The abuse-contact address RIPEstat finds for an IP, "
      "prefix or AS number, with the authoritative RIR." },

  { .id = "RIPESTAT_PREFIX_OVERVIEW_LOOKUP", .platform = "ripestat",
    .name = "RIPEstat prefix overview (fused)", .category = "cyber",
    .accepts = "domain_ip",
    .member_ids = TWINS("RIPESTAT_PREFIX_OVERVIEW", "RIPE_PREFIX_OVERVIEW"),
    .description = "RIPEstat's overview of a prefix or IP: the announcing "
      "AS numbers and holders, the covering block and routing visibility." },

  { .id = "RIPESTAT_ADDRESS_HIERARCHY_LOOKUP", .platform = "ripestat",
    .name = "RIPEstat address-space hierarchy (fused)", .category = "cyber",
    .accepts = "domain_ip",
    .member_ids = TWINS("RIPESTAT_ADDRESS_SPACE_HIERARCHY", "RIPE_ADDRESS_HIERARCHY"),
    .description = "The registry objects above, at and below an IP or "
      "prefix in RIPEstat's address-space hierarchy: allocations, "
      "assignments and their holders." },

  { .id = "RIPESTAT_REVERSE_DNS_LOOKUP", .platform = "ripestat",
    .name = "RIPEstat reverse DNS (fused)", .category = "cyber",
    .accepts = "domain_ip",
    .member_ids = TWINS("RIPESTAT_REVERSE_DNS", "RIPE_REVERSE_DNS"),
    .description = "The reverse-DNS delegations RIPEstat holds for an IP or "
      "prefix." },

  { .id = "DK_CVR_LOOKUP", .platform = "cvrapi",
    .name = "Danish company register via cvrapi.dk (fused)",
    .category = "commercial", .accepts = "company,text",
    .member_ids = TWINS("DK_CVRAPI_ENTITY", "DK_VIRK_PARTICIPANTS",
                        "DK_CVR_BRANCH_UNITS"),
    .description = "Looks a Danish company up by name or CVR number on "
      "cvrapi.dk and reads every part of the answer: the company record, "
      "its participants (owners and officers) and its production units. "
      "Needs the cvrapi.dk token the members declare." },

  /* ── hosted (2026-12-23) ───────────────────────────────────────────────
   * The owner's request: Bluesky and Mastodon account search belong in
   * SOCIAL_USERNAME, not beside it on the menu. SOCIAL_USERNAME stays the
   * hand-written collector it is (collectors/sources/social_username.c
   * registers it); this entry only names the two account searches it now
   * fans out to as one of its legs, so they are hidden from the router like
   * any family member and a vector hit on either routes to SOCIAL_USERNAME.
   * Both stay registered and runnable by id. MASTODON_ACCOUNT_SEARCH
   * (mastodon.social, resolve=true) matched MASTODON_ACCOUNTS' pattern before;
   * a named member is claimed first, so it now runs inside SOCIAL_USERNAME
   * and MASTODON_ACCOUNTS keeps the batch 95 servers. */
  { .id = "SOCIAL_USERNAME", .platform = "social-username",
    .name = "Bluesky and Mastodon account search (within Username OSINT)",
    .category = "social", .accepts = "person,text", .hosted = 1,
    .member_ids = TWINS("BLUESKY_ACTOR_SEARCH", "MASTODON_ACCOUNT_SEARCH"),
    .description = "The account searches SOCIAL_USERNAME runs beside its "
      "site-presence checks: Bluesky's public actor search (and the profile "
      "view for an exact handle or DID) and mastodon.social's account search, "
      "which resolves remote fediverse accounts: handle, display name, bio, "
      "creation date and counts." },
};
#define NFAM ((int)(sizeof FAMILIES / sizeof FAMILIES[0]))

int source_family_count(void) { return NFAM; }
const source_family *source_family_at(int i) {
  return (i >= 0 && i < NFAM) ? &FAMILIES[i] : NULL;
}
const source_family *source_family_get(const char *id) {
  if (!id) return NULL;
  for (int i = 0; i < NFAM; i++)
    if (!strcmp(FAMILIES[i].id, id)) return &FAMILIES[i];
  return NULL;
}

int source_family_url_matches(const source_family *f, const char *url) {
  if (!f || !f->pattern || !url) return 0;
  const char *p = strstr(url, "://");
  const char *rest = p ? p + 3 : url;
  if (f->exclude && fnmatch(f->exclude, rest, 0) == 0) return 0;
  return fnmatch(f->pattern, rest, 0) == 0;
}

/* ── membership, computed once ─────────────────────────────────────────── */
static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static signed char *g_of;            /* registry index → family index, -1 */
static int g_nreg;
static const char **g_ids[NFAM ? NFAM : 1];
static int g_nids[NFAM ? NFAM : 1];

static void build_once(void) {
  registry_freeze();
  const source_def **all = registry_all();
  g_nreg = registry_count();
  g_of = malloc((size_t)(g_nreg > 0 ? g_nreg : 1));
  if (!g_of) { g_nreg = 0; return; }
  memset(g_of, -1, (size_t)(g_nreg > 0 ? g_nreg : 1));
  int cap[NFAM ? NFAM : 1] = {0};
  /* Explicit member lists first: a fused twin is named, not matched. */
  for (int f = 0; f < NFAM; f++) {
    for (const char *const *m = FAMILIES[f].member_ids; m && *m; m++) {
      int i = registry_index(*m);
      if (i < 0 || i >= g_nreg || g_of[i] >= 0) continue;
      const source_def *d = all[i];
      /* a hosted family's members may be hand-written: they run through
       * their own registered run(), never through hp_spec_get */
      if (!d || !registry_is_entity_pivot(d)) continue;
      if (!FAMILIES[f].hosted &&
          (!d->engine || strcmp(d->engine, "hpengine") != 0)) continue;
      if (g_nids[f] >= cap[f]) {
        int nc = cap[f] ? cap[f] * 2 : 8;
        const char **ni = realloc(g_ids[f], (size_t)nc * sizeof *ni);
        if (!ni) break;
        g_ids[f] = ni; cap[f] = nc;
      }
      g_of[i] = (signed char)f;
      g_ids[f][g_nids[f]++] = d->id;
    }
  }
  for (int i = 0; i < g_nreg; i++) {
    if (g_of[i] >= 0) continue;                 /* already a named member */
    const source_def *d = all[i];
    if (!d || !d->engine || strcmp(d->engine, "hpengine") != 0) continue;
    if (d->update_interval_sec != 0) continue;            /* pivots only */
    if (!registry_is_entity_pivot(d)) continue;
    const hp_source *h = hp_spec_get(d->id);
    if (!h || !h->url) continue;
    for (int f = 0; f < NFAM; f++) {
      if (FAMILIES[f].member_ids) continue;     /* named members only */
      if (!source_family_url_matches(&FAMILIES[f], h->url)) continue;
      /* a SUFFIX family routes on the member's declared suffix: a row with
       * none (a ranking or reputation API on the same URL shape) is not one */
      if (FAMILIES[f].select == SF_SELECT_SUFFIX &&
          (!h->entity_suffix || !*h->entity_suffix)) continue;
      g_of[i] = (signed char)f;
      if (g_nids[f] >= cap[f]) {
        int nc = cap[f] ? cap[f] * 2 : 32;
        const char **ni = realloc(g_ids[f], (size_t)nc * sizeof *ni);
        if (!ni) break;
        g_ids[f] = ni; cap[f] = nc;
      }
      g_ids[f][g_nids[f]++] = d->id;
      break;                                    /* first family wins */
    }
  }
}

const source_family *source_family_of(const char *source_id) {
  if (!source_id) return NULL;
  pthread_once(&g_once, build_once);
  int i = registry_index(source_id);
  if (i < 0 || i >= g_nreg || !g_of || g_of[i] < 0) return NULL;
  return &FAMILIES[(int)g_of[i]];
}

int source_family_members(const source_family *f, const char *const **ids) {
  if (ids) *ids = NULL;
  if (!f) return 0;
  pthread_once(&g_once, build_once);
  int k = (int)(f - FAMILIES);
  if (k < 0 || k >= NFAM) return 0;
  if (ids) *ids = (const char *const *)g_ids[k];
  return g_nids[k];
}

int source_family_select(const source_family *f, const char *entity,
                         const char **out, int cap) {
  const char *const *ids = NULL;
  int n = source_family_members(f, &ids), k = 0;
  for (int i = 0; i < n && k < cap; i++) {
    if (f->select == SF_SELECT_SUFFIX) {
      const hp_source *h = hp_spec_get(ids[i]);
      if (!h || !hp_entity_has_suffix(entity, h->entity_suffix)) continue;
    }
    out[k++] = ids[i];
  }
  return k;
}
