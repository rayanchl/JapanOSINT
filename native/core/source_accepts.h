/* core/source_accepts.h — what a HAND-WRITTEN entity pivot accepts.
 *
 * An hpengine row's entity types are derived from its own declaration
 * (core/route_types.c reads the parameter its {q} is bound to). A
 * hand-written run() has no declaration to read: 480 of them were unlabelled
 * on 2026-12-06, so the router could not keep a person's name away from an
 * IP-reputation lookup or a vessel register.
 *
 * This is the table that labels them, one row per source, each row carrying
 * the EVIDENCE it was read from — the file:line and the code that binds the
 * entity (`"https://api.x/v1/ip/%s"`, `?query=%s`, a jo_is_ipv4() gate).
 * A source the code does not speak for is absent, never guessed. Kept in one
 * table rather than as `.accepts` on 236 definitions so the evidence sits
 * beside the label and a reviewer reads one file. source_def.accepts, when a
 * definition sets it, is used instead (the definition is the closer copy).
 *
 * Lists are in the router's vocabulary (core/route_types.h
 * route_accepts_parse); the card's older words — domain_ip, place, aircraft,
 * text — are read as aliases (docs/rules/entity-types.md).
 *
 * tests/unit/test_source_accepts.c checks that every id is registered, is a
 * pivot, and that every list parses. */
#ifndef JO_SOURCE_ACCEPTS_H
#define JO_SOURCE_ACCEPTS_H

/* The accepts list recorded for `id` ("person,text"), or NULL. */
const char *source_accepts_for(const char *id);

/* Iteration, for the test. */
int         source_accepts_count(void);
const char *source_accepts_at(int i, const char **accepts);

#endif
