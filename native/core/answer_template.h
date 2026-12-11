/* core/answer_template.{c,h} — answers a source gives for ANY entity
 * (2026-12-11).
 *
 * WHY. core/result_judge.c judges one answer at a time, and one answer cannot
 * show that it is a page template: TELEGRAM_CHANNEL_PREVIEW answered
 * `Download` + `@<word>` — the "Contact @x" page t.me serves for any name —
 * and every structural test read a title and a link, i.e. data. What shows it
 * is a SECOND question: ask the source about an entity that cannot exist and
 * compare. The pivot sweep does that (`pivot_sweep.py template`, the impossible
 * values of `probe_hp_batch.py --check-filter`): a source whose answer to two
 * different impossible entities has the same SHAPE (rj_record_shape: every
 * record's text with the entity blanked and links dropped) answers a template.
 *
 * THE TABLE. native/data/answer-templates.tsv, written by that sweep and read
 * here once per process:
 *     source_id <TAB> records <TAB> shape (16 hex) <TAB> measured <TAB> evidence
 * A dispatch whose answer has exactly a listed (source, records, shape) is
 * judged not_obtained, why `template` — whatever entity it was asked about,
 * because the shape blanks the entity. An answer with one record more or one
 * word different is not this template, and is judged as before: a match can
 * only demote the exact answer measured to be the template.
 *
 * A missing file is an empty table (nothing is demoted). */
#ifndef JO_ANSWER_TEMPLATE_H
#define JO_ANSWER_TEMPLATE_H

#define ANSWER_TEMPLATE_FILE "native/data/answer-templates.tsv"

/* 1 when (source_id, records, shape_hex) is a measured template. */
int answer_template_known(const char *source_id, int records, const char *shape_hex);

/* How many templates the table holds (loads it). */
int answer_template_count(void);

/* TEST SEAM: load the table from `path` instead (NULL = the default file),
 * dropping what was loaded. */
void answer_template_reload(const char *path);

#endif
