import React from 'react';

/**
 * What an entity node IS, as the server states it (entityapi.c `identity`):
 *   "corporate_number"  keyed on a 法人番号 — one company;
 *   "name+identifier"   a name plus an identifier the source gave;
 *   "name_only"         a NAME shared by every namesake mentioned without an
 *                       identifier — never one resolved person;
 *   null                written before identity was recorded: unknown, which
 *                       is not "resolved".
 * The server's own `identity_note` (profile only) is shown when given.
 */
const LABELS = {
  corporate_number: { text: '法人番号', tone: 'border-emerald-500/40 text-emerald-300', title: 'keyed on a corporate number: one company' },
  'name+identifier': { text: 'name + identifier', tone: 'border-sky-500/40 text-sky-300', title: 'a name plus an identifier the source gave' },
  name_only: { text: 'shared name', tone: 'border-amber-500/40 text-amber-300', title: 'a name shared by every namesake mentioned without an identifier — not one person' },
};

export function identityLabel(identity) {
  if (identity == null) return { text: 'identity unknown', tone: 'border-osint-border text-osint-muted', title: 'recorded before identity was kept: not known to be one resolved entity' };
  return LABELS[identity] || { text: String(identity), tone: 'border-osint-border text-osint-muted', title: String(identity) };
}

/** A small tag; `note` (the server's identity_note) is printed beside it when given. */
export function IdentityBadge({ identity, note, showNote = false }) {
  const l = identityLabel(identity);
  return (
    <span className="inline-flex items-center gap-1">
      <span className={`px-1.5 py-0.5 rounded border text-[10px] ${l.tone}`} title={note || l.title}>{l.text}</span>
      {showNote && note && <span className="text-[11px] text-osint-muted">{note}</span>}
    </span>
  );
}
