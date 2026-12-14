/**
 * TanStack Query setup. main.jsx mounts <QueryClientProvider client={queryClient}>
 * at the root; converted hooks read the client through useAppQueryClient(),
 * which falls back to a cache-less client when no provider is mounted (a
 * component rendered on its own, as the tests do), so a hook never throws for
 * want of a provider and never serves one test's answer to the next.
 *
 * Defaults keep the behaviour the hand-written hooks had: no automatic retry
 * (a failed request is shown as failed at once), no refetch on window focus
 * (polling hooks decide that themselves, against tab visibility).
 */
import { useContext, useSyncExternalStore } from 'react';
import { QueryClient, QueryClientContext } from '@tanstack/react-query';
import { sessionStore } from '../auth/session.js';

/** localStorage key naming the account whose data this browser holds
 *  (auth/localData.js claims it; defined here so this module needs no import
 *  of localData.js, which imports this one). */
export const LOCAL_DATA_OWNER_KEY = 'osint:local-data-owner';

export function makeQueryClient({ gcTime = 5 * 60 * 1000 } = {}) {
  return new QueryClient({
    defaultOptions: {
      queries: { retry: false, refetchOnWindowFocus: false, staleTime: 0, gcTime },
      mutations: { retry: false },
    },
  });
}

export const queryClient = makeQueryClient();
const fallbackClient = makeQueryClient({ gcTime: 0 });

export function useAppQueryClient() {
  return useContext(QueryClientContext) || fallbackClient;
}

/*
 * Query scope: every queryKey starts with [tenant, user], so one workspace's
 * (or one account's) cached answer can never be served to another. A scope
 * change (workspace switch, sign-in as someone else, sign-out, the server
 * refusing the stored workspace) also clears the cache outright, and hooks
 * re-render through useQueryScope() so their keys move to the new scope.
 */
function readOwner() {
  try { return window.localStorage.getItem(LOCAL_DATA_OWNER_KEY); } catch { return null; }
}
function readTenant() {
  try { return sessionStore.tenantId; } catch { return null; }
}
let scope = Object.freeze([readTenant() || null, readOwner() || null]);
const scopeListeners = new Set();

export function getQueryScope() { return scope; }

/** Drop every cached answer (both clients). */
export function clearQueryCache() {
  queryClient.clear();
  fallbackClient.clear();
}

/** Set the active (tenant, user). A change clears the cache and re-keys every hook. */
export function setQueryScope(tenantId, userId) {
  const next = [tenantId ? String(tenantId) : null, userId ? String(userId) : null];
  if (next[0] === scope[0] && next[1] === scope[1]) return;
  scope = Object.freeze(next);
  clearQueryCache();
  scopeListeners.forEach((fn) => { try { fn(); } catch { /* listener error */ } });
}

function subscribeScope(fn) { scopeListeners.add(fn); return () => scopeListeners.delete(fn); }

/** [tenant, user] for the front of a queryKey; re-renders on a scope change. */
export function useQueryScope() {
  return useSyncExternalStore(subscribeScope, getQueryScope, getQueryScope);
}
