/* core/reporoot.h — the ONE compile-time fallback for JO_REPO_ROOT.
 *
 * The Makefile -D's JO_REPO_ROOT to the checkout the binary is built from
 * (REPO_ROOT, derived from the Makefile's own location), so a normal build
 * never reaches the fallback below. A TU compiled without it (an IDE index, a
 * hand-rolled cc line) used to fall back, in twelve files, to a path on one
 * developer's laptop. The fallback is now "..": native/'s parent, i.e. the
 * repo root as seen from where the binary normally runs (native/bin/japanosint
 * with cwd native/), the same default core/breach_index.c already used.
 *
 * Readers that support a relocated install (core/catrust.c,
 * core/breach_index.c) consult $JO_REPO_ROOT at run time before this value;
 * the per-directory overrides (JO_DB, JO_SCHEMA, JO_EVIDENCE_DIR,
 * JO_UPLOAD_DIR, JO_API_KEYS_FILE, ...) are documented beside each reader.
 * No personal path belongs here or in any file that includes it. */
#ifndef JO_REPOROOT_H
#define JO_REPOROOT_H

#ifndef JO_REPO_ROOT
#define JO_REPO_ROOT ".."
#endif

#endif
