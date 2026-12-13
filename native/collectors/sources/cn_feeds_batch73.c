/* collectors/sources/cn_feeds_batch73.c
 * Batch 73 - the Shenzhen State-owned Assets Supervision and Administration
 * Commission's own RSS feeds.
 *
 * Batch 47 rejected https://gzw.sz.gov.cn/RSS/index.html as HTTP_000 from a
 * cloud container (docs/rejected-sources-batch47.tsv). From the repository
 * owner's machine on 2026-12-06 it answers 200 and links six feeds; four
 * carry 20 items each and are below. rss_bscx and rss_gzdt1 answer a
 * well-formed feed with no items (472 bytes) and are left out as empty.
 * The personnel feed is the one with entity value: SASAC appointments and
 * removals at Shenzhen's state-owned enterprises. */
#include "_source_macros.inc"

RSSX(cn_b73_gzw_sz_gzdt, "cn-b73-gzw-sz-gzdt",
     "深圳市国资委-[工作动态]", "深圳市国资委-[工作动态]",
     "government", "government",
     "https://gzw.sz.gov.cn/rss_gzdt/index.xml",
     "zh", "[\"gov\",\"country:cn\",\"publisher:深圳市国资委\",\"government\",\"batch:73\"]",
     21600,
     "Shenzhen SASAC — work news. Feed linked from the publisher's own RSS index; 20 items at probe 2026-12-06")

RSSX(cn_b73_gzw_sz_gzzd, "cn-b73-gzw-sz-gzzd",
     "深圳市国资委-[规章制度]", "深圳市国资委-[规章制度]",
     "government", "legal",
     "https://gzw.sz.gov.cn/rss_gzzd/index.xml",
     "zh", "[\"gov\",\"country:cn\",\"publisher:深圳市国资委\",\"legal\",\"batch:73\"]",
     21600,
     "Shenzhen SASAC — rules and regulations. Feed linked from the publisher's own RSS index; 20 items at probe 2026-12-06")

RSSX(cn_b73_gzw_sz_rsxx, "cn-b73-gzw-sz-rsxx",
     "深圳市国资委-[人事信息]", "深圳市国资委-[人事信息]",
     "government", "government",
     "https://gzw.sz.gov.cn/rss_rsxx/index.xml",
     "zh", "[\"gov\",\"country:cn\",\"publisher:深圳市国资委\",\"government\",\"batch:73\"]",
     21600,
     "Shenzhen SASAC — personnel information: appointments and removals. Feed linked from the publisher's own RSS index; 20 items at probe 2026-12-06")

RSSX(cn_b73_gzw_sz_ttgg1, "cn-b73-gzw-sz-ttgg1",
     "深圳市国资委-[通知公告]", "深圳市国资委-[通知公告]",
     "government", "government",
     "https://gzw.sz.gov.cn/rss_ttgg1/index.xml",
     "zh", "[\"gov\",\"country:cn\",\"publisher:深圳市国资委\",\"government\",\"batch:73\"]",
     21600,
     "Shenzhen SASAC — notices. Feed linked from the publisher's own RSS index; 20 items at probe 2026-12-06")

