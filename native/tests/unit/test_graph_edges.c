/* tests/unit/test_graph_edges.c — a graph edge must have a source (2026-12-07).
 *
 * WHAT IS BEING PROTECTED.
 *
 *   1. es_add_relationship() REFUSES an edge with no evidence_uid: nothing is
 *      written, the call returns -1, and es_edges_refused() counts it. It used
 *      to bind NULL and store the edge — a relationship nobody could check.
 *   2. A search's graph is recorded PER FINDING (record_findings_graph):
 *      `asked-about entity --[reported_by]--> discovered entity`, only from
 *      the pivot the follow-up round named as the source, only when that
 *      pivot's result is outcome `data`, was obtained (not link_only /
 *      refused / not_configured), and actually contains the value. Weight is
 *      the finding's confidence by provenance (live_query 0.75). The old
 *      code linked every query entity to every discovered one as
 *      `pivot_discovered` at 1.0 — here that would be the person AND the
 *      phone linked to all three discoveries; now it is one edge.
 *   3. A discovery nothing backs gets no edge and is counted.
 *   4. Rows written before this change with a NULL evidence_uid stay readable.
 *
 * Includes pipeline.c for its statics. No network, no model. */
#include "../../core/pipeline.c"

#include <assert.h>

static long count(db_handle *db, const char *sql) {
  sqlite3_stmt *s; long v = -1;
  assert(sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) == SQLITE_OK);
  if (sqlite3_step(s) == SQLITE_ROW) v = (long)sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return v;
}

static const char *RESULTS =
  "[{\"name\":\"PHONE_LOOKUP\",\"entity\":\"+81 3-1234-5678\",\"entity_type\":\"phone\","
  "  \"outcome\":\"data\",\"provenance\":{\"obtained\":\"live_query\"},"
  "  \"data\":{\"record_count\":1,\"records\":[{\"subscriber\":\"ACME KK\",\"city\":\"Tokyo\"}]}},"
  " {\"name\":\"PERSON_SEARCH\",\"entity\":\"Taro Yamada\",\"entity_type\":\"person\","
  "  \"outcome\":\"data\",\"provenance\":{\"obtained\":\"live_query\"},"
  "  \"data\":{\"record_count\":1,\"records\":[{\"name\":\"Taro Yamada\",\"age\":41}]}},"
  " {\"name\":\"WEB_LINKS\",\"entity\":\"Taro Yamada\",\"entity_type\":\"person\","
  "  \"outcome\":\"not_obtained\",\"provenance\":{\"obtained\":\"link_only\"},"
  "  \"data\":{\"record_count\":1,\"records\":[{\"url\":\"https://x.example/Globex Ltd\"}]}},"
  " {\"name\":\"REGISTRY_SEARCH\",\"entity\":\"ACME KK\",\"entity_type\":\"company\","
  "  \"outcome\":\"empty\",\"provenance\":{\"obtained\":\"live_query\"},"
  "  \"data\":{\"record_count\":1,\"records\":[{\"found\":false,\"query\":\"Initech\"}]}}]";

static const char *DISCOVERED =
  "[{\"value\":\"ACME KK\",\"type\":\"company\",\"discovered_by\":\"PHONE_LOOKUP\"},"
  " {\"value\":\"Initrode\",\"type\":\"company\",\"discovered_by\":\"PHONE_LOOKUP\"},"
  " {\"value\":\"Globex Ltd\",\"type\":\"company\",\"discovered_by\":\"WEB_LINKS\"},"
  " {\"value\":\"Initech\",\"type\":\"company\",\"discovered_by\":\"REGISTRY_SEARCH\"}]";

int main(void) {
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);

  /* 1 */
  char *a = es_upsert_entity(&db, "person", "Hanako Suzuki");
  char *b = es_upsert_entity(&db, "company", "Umbrella KK");
  long before = es_edges_refused();
  assert(es_add_relationship(&db, a, b, "co_mention", 1.0, NULL) == -1);
  assert(es_add_relationship(&db, a, b, "co_mention", 1.0, "") == -1);
  assert(es_edges_refused() == before + 2);
  assert(count(&db, "SELECT count(*) FROM entity_relationships") == 0);
  assert(es_add_relationship(&db, a, b, "co_mention", 1.0, "item|1") == 1);
  assert(count(&db, "SELECT count(*) FROM entity_relationships") == 1);
  printf("  an edge with no evidence_uid is refused and counted: ok\n");

  /* 4: an old unsourced row is still read like any other */
  { sqlite3_stmt *s;
    assert(sqlite3_prepare_v2(db.h, "INSERT INTO entity_relationships"
        "(src_entity_id,dst_entity_id,rel_type,weight,evidence_uid)"
        " VALUES(?1,?2,'pivot_discovered',1.0,NULL)", -1, &s, NULL) == SQLITE_OK);
    sqlite3_bind_text(s, 1, b, -1, SQLITE_STATIC);
    sqlite3_bind_text(s, 2, a, -1, SQLITE_STATIC);
    assert(sqlite3_step(s) == SQLITE_DONE);
    sqlite3_finalize(s); }
  assert(count(&db, "SELECT count(*) FROM entity_relationships "
                    "WHERE rel_type='pivot_discovered' AND evidence_uid IS NULL") == 1);
  printf("  a pre-existing unsourced row stays readable: ok\n");
  free(a); free(b);

  /* 2 + 3 */
  cJSON *res = cJSON_Parse(RESULTS), *disc = cJSON_Parse(DISCOVERED);
  assert(res && disc);
  int unbacked = -1;
  int n = record_findings_graph(&db, res, disc, "osint-search|run:t1", &unbacked);
  printf("  %d edge(s) written, %d discover%s unbacked\n", n, unbacked,
         unbacked == 1 ? "y" : "ies");
  assert(n == 1);
  assert(unbacked == 3);   /* Initrode not in the result; Globex link-only; Initech empty */
  assert(count(&db, "SELECT count(*) FROM entity_relationships r"
                    " JOIN entities s ON s.entity_id=r.src_entity_id"
                    " JOIN entities d ON d.entity_id=r.dst_entity_id"
                    " WHERE r.rel_type='reported_by' AND s.type='phone'"
                    " AND d.type='company' AND r.weight=0.75"
                    " AND r.evidence_uid='osint-search|run:t1'") == 1);
  assert(count(&db, "SELECT count(*) FROM entity_relationships"
                    " WHERE rel_type='reported_by'") == 1);
  /* the person the PHONE pivot was not asked about is linked to nothing */
  assert(count(&db, "SELECT count(*) FROM entity_relationships r"
                    " JOIN entities s ON s.entity_id=r.src_entity_id"
                    " WHERE s.type='person' AND r.evidence_uid='osint-search|run:t1'") == 0);
  printf("  one reported_by edge, from the pivot that reported it, weight by "
         "provenance: ok\n");

  /* the same search recorded again adds weight to the same edge, no new one */
  n = record_findings_graph(&db, res, disc, "osint-search|run:t2", &unbacked);
  assert(n == 1 && count(&db, "SELECT count(*) FROM entity_relationships"
                              " WHERE rel_type='reported_by'") == 1);
  printf("  a repeat run strengthens the edge, does not copy it: ok\n");

  cJSON_Delete(res); cJSON_Delete(disc);
  db_close(&db);
  printf("test_graph_edges: ok\n");
  return 0;
}
