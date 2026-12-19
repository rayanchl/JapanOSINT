import React, { useState } from 'react';
import { LuFolderPlus } from 'react-icons/lu';
import { api, errorMessage } from '../../api/client.js';
import { usePaged } from '../../hooks/useCases.js';
import { parseServerTime, utcString } from '../../utils/time.js';
import { useAuth } from '../../auth/AuthContext.jsx';
import { useMemberNames, authorLabel } from '../../hooks/useMembers.js';
import { Sheet, Button, Input, ErrorNotice, LoadingState, EmptyState, BoundNote, cx, toast } from '../ui/kit.jsx';

/** The UTC day of a server stamp, labelled; an unparsed value is shown as
 *  sent, with no zone label it may not carry. */
function utcDay(v) {
  const s = utcString(parseServerTime(v));
  return s ? `${s.slice(0, 10)} UTC` : String(v);
}

/**
 * "Pin to case" — the iOS `CasePickerSheet`. Lists open cases, lets the user
 * create one inline, and POSTs the reference:
 *   POST /api/cases/:id/items  { ref_type, ref_id, label? }
 * ref_type is the server's shared vocabulary:
 *   intel_item | entity | breach_item | feature | camera | search_run | attachment
 */
export function CasePickerSheet({ open, onClose, refType, refId, label, onPinned }) {
  // Keyset-paged (no server total). This used to read ONE page of 100 and
  // drop the cursor, so a workspace with more open cases could not pin to the
  // older ones and was not told they existed.
  const { rows: cases, hasMore, error, moreError, loading, loadingMore, reload, loadMore } = usePaged(
    open ? '/api/cases?status=open' : null, { limit: 100, enabled: open, deps: [open] },
  );
  const [busy, setBusy] = useState(null);
  const [pinError, setPinError] = useState(null);
  const [newName, setNewName] = useState('');
  const [creating, setCreating] = useState(false);

  const [wasOpen, setWasOpen] = useState(open);
  if (wasOpen !== open) { setWasOpen(open); if (open) { setPinError(null); setNewName(''); } }

  const pin = async (caseRow) => {
    setBusy(caseRow.id); setPinError(null);
    try {
      const body = { ref_type: refType, ref_id: String(refId) };
      if (label) body.label = String(label).slice(0, 200);
      const r = await api.post(`/api/cases/${encodeURIComponent(caseRow.id)}/items`, body);
      toast(`Pinned to ${caseRow.name || 'case'}`, { tone: 'accent' });
      onPinned?.(caseRow, r?.data ?? r);
      onClose?.();
    } catch (e) {
      setPinError(e);
    } finally { setBusy(null); }
  };

  const create = async () => {
    const name = newName.trim();
    if (!name) return;
    setCreating(true); setPinError(null);
    try {
      const r = await api.post('/api/cases', { name, priority: 0 });
      const row = r?.data ?? r;
      await reload();
      if (row?.id) await pin(row);
    } catch (e) { setPinError(e); }
    finally { setCreating(false); }
  };

  return (
    <Sheet open={open} onClose={onClose} title="Pin to case" width="max-w-md">
      <div className="space-y-3">
        <div className="text-[11px] text-osint-muted font-mono truncate">{refType} · {String(refId)}</div>
        {loading && cases.length === 0 && <LoadingState label="Loading cases…" />}
        {error && <ErrorNotice error={error} title="Could not list cases" onRetry={reload} />}
        {pinError && <ErrorNotice error={pinError} title="Pin failed" />}
        {!loading && !error && cases.length === 0 && (
          <EmptyState title="No open cases yet.">Create one below and this item becomes its first pinned reference.</EmptyState>
        )}
        {cases.length > 0 && <CaseChoices cases={cases} busy={busy} onPick={pin} />}
        {cases.length > 0 && (
          <div className="flex items-center justify-between gap-2">
            <BoundNote shown={cases.length} total={hasMore ? null : cases.length} more={hasMore} noun="open cases" />
            {hasMore && <Button size="sm" busy={loadingMore} onClick={loadMore}>Load more</Button>}
            {moreError && <span className="text-[11px] text-neon-red font-mono">next page failed — {errorMessage(moreError)}</span>}
          </div>
        )}
        <div className="flex gap-2">
          <Input placeholder="New case name…" value={newName} onChange={(e) => setNewName(e.target.value)} onKeyDown={(e) => { if (e.key === 'Enter') create(); }} />
          <Button variant="primary" busy={creating} disabled={!newName.trim()} onClick={create}><LuFolderPlus size={14} /> Create & pin</Button>
        </div>
      </div>
    </Sheet>
  );
}

/**
 * The open cases, each naming who created it — every case in the workspace is
 * listed, not only yours. Its own component so the member roster is fetched
 * only once the sheet is open and has cases to show: Sheet renders nothing
 * while closed, so this mounts on open and its hooks run on every one of its
 * renders (no hook sits behind an early return).
 */
function CaseChoices({ cases, busy, onPick }) {
  const auth = useAuth();
  const names = useMemberNames();
  const myId = auth.me?.user?.id;
  return (
    <ul className="divide-y divide-osint-border rounded-md border border-osint-border">
      {cases.map((c) => (
        <li key={c.id}>
          <button
            type="button"
            disabled={busy != null}
            onClick={() => onPick(c)}
            className={cx('w-full flex items-center justify-between gap-3 px-3 py-2 text-left hover:bg-osint-panel disabled:opacity-50')}
          >
            <span className="min-w-0">
              <span className="block text-sm text-osint-text truncate">{c.name || c.id}</span>
              <span className="block text-[11px] text-osint-muted font-mono">
                {c.status || 'open'}{c.item_count != null ? ` · ${c.item_count} items` : ''}{c.updated_at ? ` · ${utcDay(c.updated_at)}` : ''}
                {' · by '}<span title={c.created_by || undefined}>{authorLabel(c, names, { userId: myId })}</span>
              </span>
            </span>
            <span className="text-xs text-accent">{busy === c.id ? '…' : 'Pin'}</span>
          </button>
        </li>
      ))}
    </ul>
  );
}

/** Button + sheet in one, for toolbars: <PinToCaseButton refType="intel_item" refId={uid} label={title} /> */
export default function PinToCaseButton({ refType, refId, label, size = 'sm', className, children }) {
  const [open, setOpen] = useState(false);
  if (refId == null) return null;
  return (
    <>
      <Button size={size} className={className} onClick={() => setOpen(true)} title="Pin to case">
        <LuFolderPlus size={13} /> {children ?? 'Pin to case'}
      </Button>
      <CasePickerSheet open={open} onClose={() => setOpen(false)} refType={refType} refId={refId} label={label} />
    </>
  );
}
