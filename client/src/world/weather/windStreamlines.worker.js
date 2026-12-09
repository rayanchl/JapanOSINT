/**
 * OSIRIS — the Wind layer's streamlines, made off the main thread. A full set
 * takes the best part of a tenth of a second, and while the time slider plays
 * they are remade several times a second; here that never holds up the map.
 *
 * Ported from OSIRIS src/lib/wind-streamlines.worker.ts (MIT).
 */
import { createWindBaker } from './windStreamlines.js';

const bake = createWindBaker();

self.onmessage = ({ data: { id, field, ...request } }) => {
  const { vertices, count, paths, seeds } = bake(field, request);
  self.postMessage({ id, vertices, count, paths, seeds }, [vertices.buffer, seeds.buffer]);
};
