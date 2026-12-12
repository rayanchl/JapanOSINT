/* core/static_cadence.h — rows whose data does not move in time.
 *
 * A registry, a boundary layer, a WordPress page collection or a dataset
 * catalogue read every six hours costs its upstream a request and stores
 * nothing new. tools/static_cadence_sweep.py reads every scheduled row's own
 * declaration (`--source-meta`) and names the static ones in
 * core/static_cadence.def, with the evidence per row in
 * docs/static-cadence-*.tsv. A row in that table:
 *
 *   - runs at its CLASSIFIED interval (a week or a month, or its own declared
 *     interval when that is slower) above the system-wide cadence policy,
 *     which still applies its ceiling if an operator set one;
 *   - while a page_resume cycle is in progress runs at the policy cadence
 *     instead, so a collection read over several runs is not stretched over
 *     several months;
 *   - and after complete reads that changed nothing it is stretched further
 *     (sched_stable_stretch, core/scheduler.c), back to its classified
 *     interval on the first run that changes anything.
 *
 * An operator's per-source interval still outranks all of it. */
#ifndef JO_STATIC_CADENCE_H
#define JO_STATIC_CADENCE_H

/* The classified interval for `id` (> 0), or 0 when the row is not in the
 * table. `cls` (may be NULL) receives the class name. */
long static_cadence_for(const char *id, const char **cls);
/* Rows in the table, and the i-th (for tests and the source pages). */
int static_cadence_count(void);
const char *static_cadence_at(int i, long *interval, const char **cls);

#endif
