/**
 * "Wall" button in a camera's MapPopup header: puts the camera on the camera
 * wall (features/cameraWall.jsx) beside the others already open. Renders
 * nothing for a feature that is not a camera of a camera layer.
 */
import { useState } from 'react';
import { normalizeCamera } from './normalize.js';
import { ensureDetails } from './details.js';
import { openCamera } from './wallStore.js';

export default function AddToWallButton({ feature, layerType }) {
  const [busy, setBusy] = useState(false);
  const cam = normalizeCamera(feature, layerType);
  if (!cam) return null;
  const add = () => {
    if (!cam.needsDetails) { openCamera(cam); return; }
    // A slim feature: fetch its details first; a failed lookup opens what we have.
    setBusy(true);
    ensureDetails([cam.detailsId])
      .then(() => openCamera(normalizeCamera(feature, layerType) || cam))
      .finally(() => setBusy(false));
  };
  return (
    <button
      type="button"
      onClick={add}
      disabled={busy}
      title="Add this camera to the camera wall"
      className="px-1.5 py-0.5 text-[10px] rounded border border-osint-border text-gray-400 hover:text-neon-cyan hover:border-neon-cyan/50 disabled:opacity-50"
    >
      {busy ? '…' : 'Wall'}
    </button>
  );
}
