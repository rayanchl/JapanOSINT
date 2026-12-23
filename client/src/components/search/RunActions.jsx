import React, { useEffect, useState } from 'react';
import { LuBookmark, LuLink } from 'react-icons/lu';
import { api } from '../../api/client.js';
import { Sheet, Button, Input, Field, ErrorNotice, Pill, CopyButton, LoadingState, toast } from '../ui/kit.jsx';
import SaveStarButton from '../saved/SaveStarButton.jsx';
import PinToCaseButton from '../cases/CasePickerSheet.jsx';

/**
 * Save-search sheet (SaveSearchSheet on iOS). A saved search is shared with
 * the workspace (every member sees it, only its author edits or deletes it):
 * POST /api/saved-searches { name?, kind, params } — `kind` is fixed once
 * saved, and only `intel` searches can later become alert rules.
 */
export function SaveSearchSheet({ open, onClose, query, kind = 'osint' }) {
  const [name, setName] = useState('');
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState(null);
  // Opening, or a changed query, re-seeds the name: derived while rendering.
  const [seeded, setSeeded] = useState(null);
  if (!seeded || seeded.open !== open || seeded.query !== query) {
    setSeeded({ open, query });
    if (open) { setName(query || ''); setError(null); }
  }
  const save = async () => {
    setBusy(true); setError(null);
    try {
      const body = { kind, params: { q: query } };
      if (name.trim()) body.name = name.trim();
      const r = await api.post('/api/saved-searches', body);
      toast(`Saved “${r?.data?.name || query}”`, { tone: 'accent' });
      onClose?.();
    } catch (e) { setError(e); }
    finally { setBusy(false); }
  };
  return (
    <Sheet open={open} onClose={onClose} title="Save search" width="max-w-md"
      footer={<><Button onClick={onClose}>Cancel</Button><Button variant="primary" busy={busy} onClick={save}>Save</Button></>}>
      <div className="space-y-3">
        <Field label="Name" hint="Optional. An unnamed saved search still works — it just shows its query instead of a title.">
          <Input value={name} onChange={(e) => setName(e.target.value)} placeholder="Optional" />
        </Field>
        <div className="flex items-center gap-2 text-xs">
          <Pill tone="accent">{kind.toUpperCase()}</Pill>
          <span className="font-mono text-osint-text truncate">{query}</span>
        </div>
        <div className="text-[11px] text-osint-muted">
          {kind === 'intel'
            ? 'Intel searches can later be turned into an alert rule from Cases → Searches.'
            : 'Only intel searches can later become alert rules — this kind cannot. The kind is fixed once saved.'}
          {' '}Everyone in this workspace will see it; only you can rename or delete it.
        </div>
        {error && <ErrorNotice error={error} title="Save failed" />}
      </div>
    </Sheet>
  );
}

/**
 * Share-view sheet (PermalinkShareSheet on iOS). `/api/permalink` is a
 * stateless codec: the token carries VIEW STATE ONLY and is not a grant.
 *
 * Only `q` goes into the token. It used to carry this run's request_id, and
 * the recipient's client re-attached to that run's results — results the
 * search endpoints do not (yet) scope to the recipient's workspace. With the
 * query alone the recipient's client re-runs it in their own workspace, which
 * is the only promise this sheet can honestly make.
 */
export function SearchShareSheet({ open, onClose, query }) {
  const [state, setState] = useState({ minting: false, link: null, error: null });
  // (Re)opening or a changed query starts a mint: flagged while rendering.
  const mintKey = open ? `q:${query}` : null;
  const [prevMintKey, setPrevMintKey] = useState(null);
  if (prevMintKey !== mintKey) { setPrevMintKey(mintKey); if (mintKey) setState({ minting: true, link: null, error: null }); }
  useEffect(() => {
    if (!open) return undefined;
    let alive = true;
    api.post('/api/permalink', { kind: 'osint', params: { q: query } })
      .then((r) => {
        if (!alive) return;
        const token = r?.data?.token;
        if (!token) throw new Error('the server returned no token');
        setState({ minting: false, link: `${window.location.origin}/search?t=${encodeURIComponent(token)}`, error: null });
      })
      .catch((e) => { if (alive) setState({ minting: false, link: null, error: e }); });
    return () => { alive = false; };
  }, [open, query]);
  return (
    <Sheet open={open} onClose={onClose} title="Share view" width="max-w-md" footer={<Button onClick={onClose}>Close</Button>}>
      <div className="space-y-3">
        <div className="text-[11px] text-osint-muted">Re-runs the search for <span className="font-mono text-osint-text">{query}</span>.</div>
        {state.minting && <LoadingState label="Minting link…" />}
        {state.error && <ErrorNotice error={state.error} title="Could not create the link" />}
        {state.link && (
          <div className="space-y-2">
            <div className="font-mono text-xs text-osint-text break-all rounded-md border border-osint-border bg-osint-bg p-2 select-all">{state.link}</div>
            <div className="flex gap-2">
              <CopyButton text={state.link} label="Copy link" size="md" />
              {typeof navigator !== 'undefined' && navigator.share && (
                <Button onClick={() => navigator.share({ title: `JapanOSINT: ${query}`, url: state.link }).catch(() => {})}>Share…</Button>
              )}
            </div>
          </div>
        )}
        <div className="rounded-md border border-osint-border bg-osint-bg/50 p-2 text-[11px] text-osint-muted">
          <span className="text-osint-text font-medium">Not a grant.</span> The link carries only the query text — not these results. Whoever opens it signs in with their own account, and the recipient re-runs the query in their own workspace.
        </div>
      </div>
    </Sheet>
  );
}

/** The Search card's header icon buttons (OSINTsaas action cluster). */
export const ACTION_ICON_BTN = 'inline-flex items-center justify-center px-3 py-1.5 rounded-lg border border-osint-border text-osint-muted hover:bg-osint-panel hover:text-osint-text transition-colors duration-150';

/** Toolbar for a completed run: star, pin to case, save search, share.
 *  `compact`: icon buttons for the card header (OSINTsaas order: save search,
 *  star, pin to case, share), each keeping its label as its accessible name. */
export default function RunActions({ requestId, query, link, compact = false }) {
  const [saveOpen, setSaveOpen] = useState(false);
  const [shareOpen, setShareOpen] = useState(false);
  if (compact) {
    return (
      <>
        <button type="button" onClick={() => setSaveOpen(true)} title="Save this search" aria-label="Save search" className={ACTION_ICON_BTN}><LuBookmark size={16} aria-hidden="true" /></button>
        <SaveStarButton item={{ kind: 'search_run', refId: requestId, displayName: query, link }} className="!px-3 !py-1.5 !rounded-lg [&>svg]:w-4 [&>svg]:h-4" />
        <PinToCaseButton refType="search_run" refId={requestId} label={query} className="!h-auto !px-3 !py-1.5 !rounded-lg !text-osint-muted hover:!bg-osint-panel">
          <span className="sr-only">Pin to case</span>
        </PinToCaseButton>
        <button type="button" onClick={() => setShareOpen(true)} title="Share a link to this view" aria-label="Share view" className={ACTION_ICON_BTN}><LuLink size={16} aria-hidden="true" /></button>
        <SaveSearchSheet open={saveOpen} onClose={() => setSaveOpen(false)} query={query} />
        <SearchShareSheet open={shareOpen} onClose={() => setShareOpen(false)} query={query} />
      </>
    );
  }
  return (
    <div className="flex flex-wrap items-center gap-1.5">
      <SaveStarButton size="sm" item={{ kind: 'search_run', refId: requestId, displayName: query, link }} />
      <PinToCaseButton refType="search_run" refId={requestId} label={query} />
      <Button size="sm" onClick={() => setSaveOpen(true)} title="Save this search"><LuBookmark size={12} /> Save search</Button>
      <Button size="sm" onClick={() => setShareOpen(true)} title="Share a link to this view"><LuLink size={12} /> Share</Button>
      <SaveSearchSheet open={saveOpen} onClose={() => setSaveOpen(false)} query={query} />
      <SearchShareSheet open={shareOpen} onClose={() => setShareOpen(false)} query={query} />
    </div>
  );
}
