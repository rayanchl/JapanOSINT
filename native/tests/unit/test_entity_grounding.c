/* tests/unit/test_entity_grounding.c — an extracted value is kept only when
 * the item's own text holds it (core/entity_enrich.c, entity_value_grounded).
 *
 * The extraction grammar now admits any script, so a model that translates,
 * romanises or completes a name can write anything; this check is what keeps
 * such a value out of the graph. Both sides are jpnorm-folded (width, kana
 * script, Latin case, whitespace); a phone number also matches with its
 * separators removed. Offline, no DB. */
#include "../../core/entity_enrich.c"
#include <assert.h>
#include <stdio.h>

static int g(const char *text, const char *value, const char *type) {
  char *f = jpnorm_fold_dup(text);
  assert(f);
  int r = entity_value_grounded(f, value, type);
  free(f);
  return r;
}

int main(void) {
  const char *item = "トヨタ自動車の田中太郎社長は、ＮＴＴドコモとの提携を発表した。"
                     "問い合わせ: 03-1234-5678 / Info@Example.JP";
  /* as written, and in another width / kana script / case */
  assert(g(item, "田中太郎", "person"));
  assert(g(item, "トヨタ自動車", "company"));
  assert(g(item, "NTTドコモ", "company"));          /* full-width in the item */
  assert(g(item, "ntt ドコモ", "company") == 0);    /* a space the item lacks */
  assert(g(item, "とよた自動車", "company"));        /* kana script folds */
  assert(g(item, "info@example.jp", "email"));
  /* what the item does not say */
  assert(!g(item, "Tanaka Taro", "person") && "a romanisation is not in the text");
  assert(!g(item, "Toyota Motor Corporation", "company") && "nor a translation");
  assert(!g(item, "田中太郎氏", "person") && "nor a completion");
  assert(!g(item, "", "person"));
  /* phone: separators differ */
  assert(g(item, "03 1234 5678", "phone"));
  assert(g(item, "(03)1234-5678", "phone"));
  assert(!g(item, "03 1234 5678", "username") && "only a phone is compacted");
  assert(!g(item, "03-1234-5679", "phone"));
  assert(entity_enrich_ungrounded() == 0);

  /* Mention confidence is the grounding's, not the model's label: as written
   * is the "exact" prior, found only after folding the "folded" prior. */
  assert(mention_conf(NULL, item, NULL, "田中太郎") == threshold_get("mention_prior_exact"));
  assert(mention_conf(NULL, item, NULL, "NTTドコモ") == threshold_get("mention_prior_folded"));
  assert(threshold_get("mention_prior_exact") > threshold_get("mention_prior_folded"));

  /* The item's own 法人番号 keys the company the item is ABOUT (named as its
   * title), and nothing else it mentions. */
  { char j[14];
    const char *props = "{\"corporate_number\":\"1180301018771\"}";
    assert(item_corp_number(props, "トヨタ自動車", "とよた自動車", j) &&
           !strcmp(j, "1180301018771"));
    assert(!item_corp_number(props, "トヨタ自動車の決算", "トヨタ自動車", j) &&
           "a company the record is not about");
    assert(!item_corp_number("{\"corporate_number\":\"1180301018772\"}",
                             "トヨタ自動車", "トヨタ自動車", j) && "check digit");
    assert(item_corp_number("{\"corporateNumber\":1180301018771}",
                            "トヨタ自動車", "トヨタ自動車", j) && "a number field");
    assert(!item_corp_number(NULL, "トヨタ自動車", "トヨタ自動車", j));
  }
  printf("test_entity_grounding: ok\n");
  return 0;
}
