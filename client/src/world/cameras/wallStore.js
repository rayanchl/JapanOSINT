/**
 * The camera wall's state, shared by the two map features that touch it: the
 * wall itself (opens on marker clicks) and the live previews (open on a tile
 * click). A tiny external store, read with useSyncExternalStore.
 *
 * JapanOSINT glue around the OSIRIS camera-wall rules (camera-wall.ts, MIT).
 */
import { useSyncExternalStore } from 'react';
import { addToWall, removeFromWall, WALL_MAX } from './cameraWall.js';

let state = { cameras: [], focused: null, notice: null, pulse: null };
const subs = new Set();

function set(patch) {
  state = { ...state, ...patch };
  subs.forEach((fn) => fn());
}

export function getWallState() {
  return state;
}

export function subscribeWall(fn) {
  subs.add(fn);
  return () => subs.delete(fn);
}

export function useWallState() {
  return useSyncExternalStore(subscribeWall, getWallState, getWallState);
}

/** Open a camera on the wall. Returns 'added' | 'open' | 'refused'. */
export function openCamera(cam) {
  if (!cam?.id) return 'refused';
  const r = addToWall(state.cameras, [cam]);
  if (r.added.length) {
    set({ cameras: r.wall, focused: cam.id });
    return 'added';
  }
  if (r.open.length) {
    set({ focused: cam.id, pulse: { id: cam.id, ts: Date.now() } });
    return 'open';
  }
  set({ notice: { text: `Wall full (${WALL_MAX}/${WALL_MAX}): close a camera to add another`, ts: Date.now() } });
  return 'refused';
}

export function closeCamera(id) {
  const cameras = removeFromWall(state.cameras, id);
  set({ cameras, focused: state.focused === id ? null : state.focused });
}

export function closeAllCameras() {
  set({ cameras: [], focused: null });
}

export function focusCamera(id) {
  if (state.focused !== id) set({ focused: id });
}

/** Test hook. */
export function _resetWall() {
  state = { cameras: [], focused: null, notice: null, pulse: null };
  subs.forEach((fn) => fn());
}
