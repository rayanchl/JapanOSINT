/**
 * "Save as alert": the alert editor (Alerts › Rules), opened on a new rule
 * pre-filled from a query the user just built. AlertsPage reads these params.
 *
 *   mode 'fts'  — `q` is a full-text query; new items matching it fire.
 *   mode 'llm'  — `nl_query` is a description in words (a semantic rule: new
 *                 items that mean the same thing fire); `q` may add required
 *                 keywords.
 *
 * This used to live in Console › Workspace › Queries, which re-implemented
 * the Intel full-text search and the Search run to offer it.
 */
export function saveAsAlertPath({ mode, q, nl_query: nl } = {}) {
  const p = new URLSearchParams({ tab: 'rules', new: '1', mode: mode === 'llm' ? 'llm' : 'fts' });
  if (q && String(q).trim()) p.set('q', String(q).trim());
  if (mode === 'llm' && nl && String(nl).trim()) p.set('nl_query', String(nl).trim());
  return `/console/alerts?${p.toString()}`;
}
