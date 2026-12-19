/**
 * OSIRIS — wind drawn on the GPU, as streamlines.
 *
 * Every curve is a fine, steady line in pale blue. A bright comet runs along
 * each one, tapering away behind it, so the whole map reads as the air moving
 * without a single thing wandering off. Curves are made once from the forecast
 * (windStreamlines); the GPU only moves the comets, so a frame costs one
 * instanced draw per world copy whatever the wind is doing.
 *
 * Zoomed in, a finer set made for the view is drawn instead of the globe's,
 * never alongside it: one set of curves is on the screen at a time.
 *
 * Ported from OSIRIS src/lib/wind-gl-layer.ts (MIT). MapLibre 4.7 adaptation:
 * OSIRIS (MapLibre 5) projects through the style's shader prelude
 * (projectTileFor3D) so one shader serves flat and globe. MapLibre 4 has no
 * globe and hands custom layers a plain mercator→clip `matrix`, so the vertex
 * shader multiplies by it directly, the horizon/limb fading is gone, and the
 * layer draws one instanced pass per visible world copy (the flat map repeats
 * across the antimeridian; the globe did not). Requires WebGL2 (MapLibre 4's
 * default context); on WebGL1 `onUnsupported` fires and the caller falls back
 * to particles.
 */
import { WIND_STYLE } from './windField.js';
import {
  boundsContain,
  cameraHeight,
  createWindBaker,
  padBounds,
  windHeightFade,
  windLevel,
  windSeedCount,
  windSpacing,
  WIND_NARROW_PATH_LIMIT,
  WIND_PATH_LIMIT,
  WIND_STRIDE,
} from './windStreamlines.js';

export const WIND_GL_LAYER_ID = 'world-wind-streamlines';
/** Line width, in CSS pixels. */
const WIDTH = 2.4;
/** Comets travel this many curve-lengths a second, at speed 1. */
const FLOW = 0.16;
/** How much of a curve a comet's tail covers at the default tail length. */
const TAIL_AT_DEFAULT = 0.32;
const DEFAULT_TRAIL = WIND_STYLE.trail;
/** The least time between repaints: wind is drawn at 30 Hz. */
const FRAME_MS = 33;
/** Fewest ms between rebuilds of the curves while the wind is changing under them. */
const BAKE_GAP_MS = 120;
const MAX_DENSITY = 2;
const MIN_DENSITY = 0.25;
/** A view's set reaches this share of the view again past every side, so a short pan stays inside it. */
const DETAIL_PAD = 0.25;
/** The set is made again once the view comes this near its edge. */
const DETAIL_MARGIN = 0.08;
/** Most seeds a view's set may try: a tilted view out to the horizon takes a coarser level rather than more time. */
const MAX_DETAIL_SEEDS = 40000;

const VERT = `#version 300 es
layout(location = 0) in vec2 a_corner;  // along 0|1 and across -1..1: one corner of a segment's quad
layout(location = 1) in vec4 a_p0;      // this vertex: mercator x, y, how far along the curve, its phase
layout(location = 2) in vec4 a_p1;      // the next vertex
uniform mat4 u_matrix;
uniform vec2 u_viewport;
uniform float u_width;   // line width, device px
uniform float u_offset;  // world copy, in mercator x
out float v_along;
out float v_across;
out float v_phase;

vec2 screen(vec4 c) { return c.xy / c.w * u_viewport * 0.5; }

void main() {
  vec4 c0 = u_matrix * vec4(a_p0.x + u_offset, a_p0.y, 0.0, 1.0);
  vec4 c1 = u_matrix * vec4(a_p1.x + u_offset, a_p1.y, 0.0, 1.0);
  // The step from one curve's last vertex to the next curve's first is not a segment.
  if (a_p1.z < a_p0.z || c0.w <= 0.0 || c1.w <= 0.0) {
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    v_along = 0.0; v_across = 0.0; v_phase = 0.0;
    return;
  }
  vec2 d = screen(c1) - screen(c0);
  float len = length(d);
  vec2 dir = len > 1e-4 ? d / len : vec2(1.0, 0.0);
  vec2 normal = vec2(-dir.y, dir.x);
  bool end = a_corner.x > 0.5;
  vec4 c = end ? c1 : c0;
  // Multiplying by w cancels the perspective divide: a constant width on screen.
  c.xy += normal * a_corner.y * u_width / u_viewport * c.w;
  gl_Position = c;
  v_along = end ? a_p1.z : a_p0.z;
  v_across = a_corner.y * 0.5 + 0.5;
  v_phase = a_p0.w;
}`;

// A steady fine curve, and a bright comet that runs along it, tapering behind its tip.
const FRAG = `#version 300 es
precision highp float;
in float v_along;
in float v_across;
in float v_phase;
uniform float u_time;   // comet clock, seconds
uniform float u_ghost;  // opacity of the curve itself
uniform float u_fade;   // 0..1, with the camera's height
uniform float u_tail;   // how far back a comet's tail reaches, as a share of the curve
out vec4 fragColor;
void main() {
  float behind = fract(u_time * ${FLOW.toFixed(2)} + v_phase - v_along);
  float tail = 1.0 - smoothstep(0.0, u_tail, behind);
  float tip = 1.0 - smoothstep(0.0, 0.045, behind);
  float ends = smoothstep(0.0, 0.055, v_along) * (1.0 - smoothstep(0.945, 1.0, v_along));
  float edge = 1.0 - smoothstep(0.26, 0.5, abs(v_across - 0.5));
  vec3 col = mix(vec3(0.50, 0.79, 0.90), vec3(0.91, 0.99, 1.0), tip);
  float a = (u_ghost + 0.64 * tail + 0.16 * tip) * ends * edge * u_fade;
  if (a < 0.004) discard;
  fragColor = vec4(col * a, a);
}`;

function compile(gl, type, src) {
  const sh = gl.createShader(type);
  gl.shaderSource(sh, src);
  gl.compileShader(sh);
  if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) {
    const log = gl.getShaderInfoLog(sh);
    gl.deleteShader(sh);
    throw new Error(`wind layer shader failed: ${log}`);
  }
  return sh;
}

/** The part of the world in view, as [west, south, east, north]; east may run past 180. */
export function viewBounds(map) {
  const box = map.getBounds();
  const west = box.getWest();
  let east = box.getEast();
  if (east < west) east += 360;
  const south = Math.max(-90, box.getSouth());
  const north = Math.min(90, box.getNorth());
  return east - west >= 360 ? [-180, south, 180, north] : [west, south, east, north];
}

/** World copies (integer mercator-x offsets) a view of [west..east] longitudes touches. */
export function worldCopies(west, east) {
  const a = Math.floor((west + 180) / 360);
  const b = Math.floor((east + 180) / 360);
  const out = [];
  for (let k = Math.max(-2, a); k <= Math.min(2, b); k++) out.push(k);
  return out.length ? out : [0];
}

/** Is a view's set right for the map as it is now: zoomed in about as far, and over all of the view? */
function covers(cover, map) {
  const level = windLevel(map.getZoom());
  return level > 0 && Math.abs(level - cover.level) <= 1 && boundsContain(cover.bounds, viewBounds(map));
}

const noCurves = () => ({ vao: null, buffer: null, lines: null, instances: 0, dirty: false });

export function createWindGlLayer({ onUnsupported } = {}) {
  let gl = null;
  let map = null;
  let program = null;
  let uniforms = null;
  let corners = null;
  const globe = noCurves();
  const detail = noCurves();
  let cover = null;
  let speed = WIND_STYLE.speed;
  let trail = WIND_STYLE.trail;
  let clock = 0;
  let last = 0;
  let timer = null;
  const reduced = typeof matchMedia === 'function' && matchMedia('(prefers-reduced-motion: reduce)').matches;

  const attach = (curves) => {
    curves.buffer = gl.createBuffer();
    curves.vao = gl.createVertexArray();
    gl.bindVertexArray(curves.vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, corners);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
    gl.vertexAttribDivisor(0, 0);
    // A segment is one vertex and the next, so the same buffer is bound twice, a vertex apart.
    gl.bindBuffer(gl.ARRAY_BUFFER, curves.buffer);
    const stride = WIND_STRIDE * 4;
    gl.enableVertexAttribArray(1);
    gl.vertexAttribPointer(1, 4, gl.FLOAT, false, stride, 0);
    gl.vertexAttribDivisor(1, 1);
    gl.enableVertexAttribArray(2);
    gl.vertexAttribPointer(2, 4, gl.FLOAT, false, stride, stride);
    gl.vertexAttribDivisor(2, 1);
    gl.bindVertexArray(null);
    curves.dirty = true;
  };
  const detach = (curves) => {
    if (gl) {
      if (curves.vao) gl.deleteVertexArray(curves.vao);
      if (curves.buffer) gl.deleteBuffer(curves.buffer);
    }
    curves.vao = curves.buffer = null;
    curves.dirty = true;
  };
  const load = (curves, next) => {
    curves.lines = next;
    curves.instances = next ? Math.max(0, next.count - 1) : 0;
    curves.dirty = true;
    map?.triggerRepaint();
  };

  return {
    id: WIND_GL_LAYER_ID,
    type: 'custom',
    renderingMode: '2d',

    onAdd(m, context) {
      map = m;
      if (typeof WebGL2RenderingContext === 'undefined' || !(context instanceof WebGL2RenderingContext)) {
        gl = null;
        onUnsupported?.('WebGL2 not available');
        return;
      }
      gl = context;
      try {
        const vs = compile(gl, gl.VERTEX_SHADER, VERT);
        const fs = compile(gl, gl.FRAGMENT_SHADER, FRAG);
        program = gl.createProgram();
        gl.attachShader(program, vs);
        gl.attachShader(program, fs);
        gl.linkProgram(program);
        gl.deleteShader(vs);
        gl.deleteShader(fs);
        if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(program));
      } catch (err) {
        console.error('[world/wind] streamlines:', err.message);
        gl = null;
        onUnsupported?.(err.message);
        return;
      }
      uniforms = {};
      for (const name of ['u_matrix', 'u_viewport', 'u_width', 'u_offset', 'u_time', 'u_ghost', 'u_fade', 'u_tail']) {
        uniforms[name] = gl.getUniformLocation(program, name);
      }
      corners = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, corners);
      gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([0, -1, 1, -1, 0, 1, 0, 1, 1, -1, 1, 1]), gl.STATIC_DRAW);
      attach(globe);
      attach(detail);
    },

    onRemove() {
      if (timer) clearTimeout(timer);
      timer = null;
      if (gl) {
        detach(globe);
        detach(detail);
        if (corners) gl.deleteBuffer(corners);
        if (program) gl.deleteProgram(program);
      }
      corners = null;
      program = null;
      gl = null;
      map = null;
    },

    setStreamlines(next) { load(globe, next); },

    setDetail(next, at) {
      cover = next && at ? at : null;
      load(detail, cover ? next : null);
    },

    setLook(look) {
      speed = look.speed;
      trail = look.trail;
      map?.triggerRepaint();
    },

    render(_context, input) {
      if (!gl || !map || !program) return;
      // MapLibre 4 passed the mercator->clip matrix itself; MapLibre 5+ (this
      // client runs 6) passes CustomRenderMethodInput, whose
      // defaultProjectionData.mainMatrix is that same matrix under mercator.
      const matrix = ArrayBuffer.isView(input) || Array.isArray(input)
        ? input
        : (input?.defaultProjectionData?.mainMatrix ?? input?.modelViewProjectionMatrix);
      if (!matrix) return;
      // The view's own set when it fits the view, else the globe's; never both.
      const curves = detail.instances > 0 && cover && covers(cover, map) ? detail : globe;
      if (!curves.vao || !curves.buffer) return;
      if (curves.dirty) {
        const { lines } = curves;
        gl.bindBuffer(gl.ARRAY_BUFFER, curves.buffer);
        gl.bufferData(gl.ARRAY_BUFFER, lines ? lines.vertices.subarray(0, lines.count * WIND_STRIDE) : new Float32Array(0), gl.DYNAMIC_DRAW);
        curves.dirty = false;
      }
      if (curves.instances <= 0) return;
      const fade = windHeightFade(cameraHeight(map.getZoom(), map.getCenter().lat, map.getCanvas().clientHeight));
      if (fade <= 0) return;

      const now = performance.now();
      if (!reduced) clock += Math.min(0.1, last ? (now - last) / 1000 : 0) * speed;
      last = now;

      gl.useProgram(program);
      gl.uniformMatrix4fv(uniforms.u_matrix, false, matrix);
      gl.uniform2f(uniforms.u_viewport, gl.drawingBufferWidth, gl.drawingBufferHeight);
      gl.uniform1f(uniforms.u_width, WIDTH * (gl.drawingBufferWidth / Math.max(1, map.getCanvas().clientWidth)));
      gl.uniform1f(uniforms.u_time, clock % 10000);
      gl.uniform1f(uniforms.u_ghost, reduced ? 0.34 : 0.25);
      gl.uniform1f(uniforms.u_fade, fade);
      gl.uniform1f(uniforms.u_tail, Math.max(0.04, Math.min(0.9, TAIL_AT_DEFAULT * trail / DEFAULT_TRAIL)));

      // Premultiplied alpha; no depth, so nothing fights terrain or the basemap.
      gl.disable(gl.DEPTH_TEST);
      gl.depthMask(false);
      gl.disable(gl.STENCIL_TEST);
      gl.disable(gl.CULL_FACE);
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      gl.bindVertexArray(curves.vao);
      const [west, , east] = viewBounds(map);
      for (const k of worldCopies(west, east)) {
        gl.uniform1f(uniforms.u_offset, k);
        gl.drawArraysInstanced(gl.TRIANGLES, 0, 6, curves.instances);
      }
      gl.bindVertexArray(null);

      // The comets move, so another frame is due; the map does not otherwise know.
      if (!reduced && !timer) {
        timer = setTimeout(() => { timer = null; map?.triggerRepaint(); }, FRAME_MS);
      }
    },
  };
}

/**
 * The Wind layer's drawing: curves from the wind field, on a custom layer that
 * puts itself back after a style change. Make one for a map, give it fields as
 * the slider moves, and remove it when the layer goes off. The curves are made
 * in a worker; one set is made at a time, and only for the newest wind.
 */
export class WindOverlay {
  constructor(map, { onUnsupported } = {}) {
    this.map = map;
    this.layer = createWindGlLayer({ onUnsupported });
    this.field = null;
    this.version = 0;
    this.style = { ...WIND_STYLE };
    this.timer = null;
    this.lastBake = 0;
    this.worker = null;
    this.inline = false;
    this.bakeHere = createWindBaker();
    this.pending = null;
    this.request = 0;
    this.globe = null;
    this.detail = null;
    this.narrow = this.isNarrow();
    this.ensure = this.ensure.bind(this);
    this.onResize = this.onResize.bind(this);
    this.onMoveEnd = this.onMoveEnd.bind(this);
    this.ensure();
    map.on('style.load', this.ensure);
    map.on('styledata', this.ensure);
    map.on('resize', this.onResize);
    map.on('moveend', this.onMoveEnd);
  }

  /** The wind to draw, in m/s; null draws nothing. */
  setField(field) {
    this.field = field;
    this.version++;
    if (!field) {
      this.layer.setStreamlines(null);
      this.layer.setDetail(null);
      this.globe = this.detail = null;
      this.request++;
      return;
    }
    this.schedule();
  }

  setStyle(style) {
    const recount = style.density !== undefined && style.density !== this.style.density;
    Object.assign(this.style, style);
    this.layer.setLook({ speed: this.style.speed, trail: this.style.trail });
    if (recount && this.field) this.schedule();
  }

  remove() {
    if (this.timer) clearTimeout(this.timer);
    this.timer = null;
    this.worker?.terminate();
    this.worker = null;
    this.map.off('style.load', this.ensure);
    this.map.off('styledata', this.ensure);
    this.map.off('resize', this.onResize);
    this.map.off('moveend', this.onMoveEnd);
    try { if (this.map.getLayer(WIND_GL_LAYER_ID)) this.map.removeLayer(WIND_GL_LAYER_ID); } catch { /* style gone */ }
  }

  ensure() {
    try {
      if (!this.map.isStyleLoaded() || this.map.getLayer(WIND_GL_LAYER_ID)) return;
      this.map.addLayer(this.layer);
      // A new style means a new layer instance on the GPU side: its buffers need refilling.
      if (this.field) { this.globe = this.detail = null; this.schedule(); }
    } catch { /* style mid-swap; style.load will call again */ }
  }

  isNarrow() { return this.map.getContainer().clientWidth < 700; }

  onResize() {
    const narrow = this.isNarrow();
    if (narrow === this.narrow) return;
    this.narrow = narrow;
    if (this.field) this.schedule();
  }

  onMoveEnd() { if (this.field) this.schedule(); }

  count() {
    const density = Math.min(MAX_DENSITY, Math.max(MIN_DENSITY, this.style.density));
    return Math.round((this.narrow ? WIND_NARROW_PATH_LIMIT : WIND_PATH_LIMIT) * density);
  }

  /** The set to make next, if any: zoomed in, the view's own; then the globe's, which stands in meanwhile. */
  next() {
    const count = this.count();
    const version = this.version;
    const level = windLevel(this.map.getZoom());
    const globe = this.globe;
    const globeJob = { kind: 'globe', count, level: 0, version };
    if (level > 0) {
      const view = viewBounds(this.map);
      const detail = this.detail;
      const fits = detail?.cover && detail.version === version && detail.count === count
        && detail.cover.level === level && boundsContain(detail.cover.bounds, padBounds(view, DETAIL_MARGIN));
      if (fits) return globe && globe.count === count ? null : globeJob;
      const bounds = padBounds(view, DETAIL_PAD);
      let bake = level;
      while (bake > 0 && windSeedCount(bounds, windSpacing(count, bake)) > MAX_DETAIL_SEEDS) bake--;
      if (bake > 0) return { kind: 'detail', count, level: bake, bounds, version, cover: { level, bounds } };
    }
    return globe && globe.version === version && globe.count === count ? null : globeJob;
  }

  schedule() {
    if (this.timer || this.pending) return;
    const wait = this.lastBake ? Math.max(0, BAKE_GAP_MS - (performance.now() - this.lastBake)) : 0;
    this.timer = setTimeout(() => {
      this.timer = null;
      this.bake();
    }, wait);
  }

  bake() {
    if (!this.field || this.pending) return;
    const job = this.next();
    if (!job) return;
    const { kind, count, level, bounds } = job;
    const worker = this.getWorker();
    if (!worker) {
      this.done(job, this.bakeHere(this.field, { kind, count, level, bounds }));
      this.schedule();
      return;
    }
    this.pending = job;
    // Copied, not transferred: the slider blends the next wind into these same arrays.
    worker.postMessage({ id: ++this.request, field: this.field, kind, count, level, bounds });
  }

  done(job, lines) {
    if (job.kind === 'globe') {
      this.layer.setStreamlines(lines);
      this.globe = job;
    } else {
      this.layer.setDetail(lines, job.cover);
      this.detail = job;
    }
    this.lastBake = performance.now();
  }

  getWorker() {
    if (this.worker || this.inline) return this.worker;
    try {
      const worker = new Worker(new URL('./windStreamlines.worker.js', import.meta.url), { type: 'module' });
      worker.onmessage = ({ data }) => {
        const job = this.pending;
        this.pending = null;
        if (job && data.id === this.request && this.field) this.done(job, data);
        this.schedule();
      };
      worker.onerror = () => {
        worker.terminate();
        this.worker = null;
        this.inline = true;
        this.pending = null;
        this.schedule();
      };
      this.worker = worker;
    } catch {
      this.inline = true;
    }
    return this.worker;
  }
}
