import { TAU, clamp, lerp, smoothstep, mod, hash2, makeFbm, layerShift } from './math.js';
import { ENV, mixc } from './palette.js';
import { WORLD, TREE_SIDES, TREE_SHAPES, TREE_SHADOW, treeProfileAt } from './world.js';
import { mkCanvas } from './sprites.js';

/* ------------------------------------------------------ WebGL2 world --- */
/* Independent heightfield renderer: no runtime libraries, image assets or
   upstream shader code. The 2D canvas remains the game/HUD overlay. */
/* ------------------------------------------------------- CDLOD terrain LOD --- */
/* Continuous distance-dependent level of detail for the terrain, after Filip
   Strugar's CDLOD (https://github.com/fstrugar/CDLOD).

   The world is a quadtree of regular grids.  Every node is drawn as one
   instance of a shared 16x16 grid, and the vertex shader slides the odd
   vertices onto their even neighbours inside a distance band.  Two
   neighbouring levels therefore share the very same edge vertices, so the
   surface never cracks - and, the reason this replaced the old ray-march, a
   far ridge keeps the same silhouette while the aircraft flies.  Its shape is
   decided by fixed world-space vertices instead of by whatever a ray happened
   to sample this frame, which is what made the distant range wobble. */
const TERRAIN_GRID = 16;        // cells per node edge
const TERRAIN_LOD_K = 306;      // a cell of size c stays sharp out to K*c units
const TERRAIN_MAX_CELL = 16;    // coarser than this and the haze has taken over
const TERRAIN_ROOT = 16384;     // quadtree root size (eight world periods)

function createTerrainLOD() {
  // Height min/max pyramid, one entry per cell of the 1024-unit world period.
  // The coarsest entry covers a whole period, so a node that spans several
  // periods simply reuses it - the world is periodic.
  const MIP = [64, 32, 16, 8, 4, 2, 1];
  let mins = [], maxs = [], globalMin = 0, globalMax = 0;
  let instData = new Float32Array(4096 * 4);
  let instCount = 0;
  const range = new Float32Array(2);
  const planes = new Float32Array(16);
  const cam = new Float32Array(3);

  function build(heights) {
    mins = []; maxs = [];
    const L0 = MIP[0];
    const span = WORLD / L0;
    const lo = new Float32Array(L0 * L0), hi = new Float32Array(L0 * L0);
    for (let cy = 0; cy < L0; cy++) {
      for (let cx = 0; cx < L0; cx++) {
        let mn = Infinity, mx = -Infinity;
        for (let y = cy * span; y < cy * span + span; y++) {
          const row = y * WORLD;
          for (let x = cx * span; x < cx * span + span; x++) {
            const h = heights[row + x];
            if (h < mn) mn = h;
            if (h > mx) mx = h;
          }
        }
        lo[cy * L0 + cx] = mn; hi[cy * L0 + cx] = mx;
      }
    }
    mins.push(lo); maxs.push(hi);
    for (let i = 1; i < MIP.length; i++) {
      const p = MIP[i - 1], c = MIP[i];
      const nlo = new Float32Array(c * c), nhi = new Float32Array(c * c);
      for (let cy = 0; cy < c; cy++) {
        for (let cx = 0; cx < c; cx++) {
          let mn = Infinity, mx = -Infinity;
          for (let y = cy * 2; y < cy * 2 + 2; y++) {
            for (let x = cx * 2; x < cx * 2 + 2; x++) {
              const a = mins[i - 1][y * p + x], b = maxs[i - 1][y * p + x];
              if (a < mn) mn = a;
              if (b > mx) mx = b;
            }
          }
          nlo[cy * c + cx] = mn; nhi[cy * c + cx] = mx;
        }
      }
      mins.push(nlo); maxs.push(nhi);
    }
    globalMin = mins[MIP.length - 1][0];
    globalMax = maxs[MIP.length - 1][0];
  }

  // Height range of the node that covers [x, x+size] x [y, y+size].
  function nodeRange(x, y, size) {
    if (size >= WORLD) { range[0] = globalMin; range[1] = globalMax; return range; }
    const res = WORLD / size;
    let lvl = 0;
    while (MIP[lvl] !== res) lvl++;
    const cx = Math.floor(mod(x, WORLD) / size);
    const cy = Math.floor(mod(y, WORLD) / size);
    range[0] = mins[lvl][cy * res + cx];
    range[1] = maxs[lvl][cy * res + cx];
    return range;
  }

  function aabbDistance(x, y, size, hmin, hmax) {
    const dx = Math.max(x - cam[0], 0, cam[0] - (x + size));
    const dy = Math.max(y - cam[1], 0, cam[1] - (y + size));
    const dz = Math.max(hmin - cam[2], 0, cam[2] - hmax);
    return Math.sqrt(dx * dx + dy * dy + dz * dz);
  }

  // Conservative frustum test: keep the node when its furthest corner along
  // the plane normal still sits on the inside.
  function visible(x, y, size, hmin, hmax) {
    for (let i = 0; i < 4; i++) {
      const nx = planes[i * 4], ny = planes[i * 4 + 1], nz = planes[i * 4 + 2];
      const px = nx > 0 ? (x + size - cam[0]) : (x - cam[0]);
      const py = ny > 0 ? (y + size - cam[1]) : (y - cam[1]);
      const pz = nz > 0 ? (hmax - cam[2]) : (hmin - cam[2]);
      if (nx * px + ny * py + nz * pz < 0) return false;
    }
    return true;
  }

  function visit(x, y, size) {
    const cell = size / TERRAIN_GRID;
    const r = nodeRange(x, y, size);
    const hmin = r[0], hmax = r[1];
    const dmin = aabbDistance(x, y, size, hmin, hmax);
    // Too close for this level?  Split it and try again with finer cells.
    if (size > TERRAIN_GRID && dmin < TERRAIN_LOD_K * cell * 0.5) {
      const h = size * 0.5;
      visit(x, y, h);
      visit(x + h, y, h);
      visit(x, y + h, h);
      visit(x + h, y + h, h);
      return;
    }
    if (cell > TERRAIN_MAX_CELL) return;          // the haze covers this ground
    if (!visible(x, y, size, hmin, hmax)) return;
    if ((instCount + 1) * 4 > instData.length) {
      const bigger = new Float32Array(instData.length * 2);
      bigger.set(instData);
      instData = bigger;
    }
    const o = instCount * 4;
    instData[o] = x; instData[o + 1] = y; instData[o + 2] = size; instData[o + 3] = cell;
    instCount++;
  }

  function setPlane(i, nx, ny, nz) {
    const len = Math.hypot(nx, ny, nz) || 1;
    planes[i * 4] = nx / len; planes[i * 4 + 1] = ny / len; planes[i * 4 + 2] = nz / len;
  }

  /* Pick the nodes that cover the view.  `basis` carries the camera direction
     and the focal length, so the frustum planes match the picture exactly. */
  function select(camX, camY, camZ, basis, halfW, halfH) {
    cam[0] = camX; cam[1] = camY; cam[2] = camZ;
    const kx = halfW / basis.focal, ky = halfH / basis.focal;
    const f = basis.fwd, r = basis.right, u = basis.up;
    setPlane(0, r[0] + kx * f[0], r[1] + kx * f[1], r[2] + kx * f[2]);
    setPlane(1, -r[0] + kx * f[0], -r[1] + kx * f[1], -r[2] + kx * f[2]);
    setPlane(2, u[0] + ky * f[0], u[1] + ky * f[1], u[2] + ky * f[2]);
    setPlane(3, -u[0] + ky * f[0], -u[1] + ky * f[1], -u[2] + ky * f[2]);
    instCount = 0;
    const half = TERRAIN_ROOT * 0.5;
    visit(-half, -half, TERRAIN_ROOT);
    return instCount;
  }

  return { build, select, data: () => instData, count: () => instCount };
}

/* ---- flat lens clouds -------------------------------------------------------
   The reference plate's low clouds are plain lenses: flat cream, a hard edge,
   no volume, resting in the valleys in front of the mountains.  Each cloud is
   a main lens with two smaller side lobes, every lobe a squashed ellipsoid
   fixed in the world (a 1024 unit period of them, drifting with the wind), so
   the cloud keeps real parallax and hides behind ridges.  The scene pass
   receives the lobes near the camera; a footprint texture of the same clouds
   shades the water underneath them. */
const LENS_MAX = 32;          // ellipsoids handed to the scene pass per frame
/* Clouds of one world period.  `low` lenses lie in the valleys, below the
   cruise altitude; the rest sit just above the ceiling (the aircraft never
   climbs above 300), thin and high. */
const LENS_TILE = [
  { x: 136, y: 196, r: 124, ay: 0.60, z: 56, rz: 11, low: 1 },
  { x: 792, y: 300, r: 140, ay: 0.52, z: 55, rz: 12, low: 1 },
  { x: 250, y: 700, r: 96,  ay: 0.70, z: 57, rz: 9,  low: 1 },
  { x: 420, y: 430, r: 70,  ay: 0.62, z: 330, rz: 14, low: 0 },
  { x: 880, y: 640, r: 56,  ay: 0.66, z: 327, rz: 11, low: 0 },
];
const LENS_LOBES = [[0.56, 0.16, 0.55], [-0.71, -0.13, 0.39], [-0.35, 0.25, 0.42]];   // offset x, y and scale, as shares of the main lens
const CLOUD_SHADOW_SIZE = 256;

/* Every ellipsoid of one cloud: centre and semi-axes. */
function lensParts(c, dx, dy) {
  const lift = c.rz * (c.low ? 0.72 : 1.0);
  const parts = [{ x: c.x + dx, y: c.y + dy, z: c.z + lift * 0.40,
                   rx: c.r * 0.60, ry: c.r * c.ay, rz: lift * 1.62 }];
  for (const [x, y, size] of LENS_LOBES) {
    parts.push({ x: c.x + dx + x * c.r, y: c.y + dy + y * c.r,
                 z: c.z + lift * (size * 2.8 - 1.55), rx: c.r * size,
                 ry: c.r * c.ay * size, rz: lift * (size * 2.6 - 0.23) });
  }
  return parts;
}

// ---- distant painted ranges (WebGL main path) ---------------------------
// The Canvas 2D fallback already paints three hand-drawn ranges; the WebGL
// world reuses that idea as parallax billboard strips so the far horizon
// matches the reference plate instead of running the heightfield out to the
// fog limit.  Each strip tiles horizontally and is generated once at boot.
//
// Only the two distant layers are used here.  A third, nearer strip (dist 1500)
// was tried and removed: its body is the only thing that shows in the gap
// between the 3D peaks and the far terrain, and there it read as a hard warm
// slab across the horizon - the heightfield already provides the near range,
// and it is the stable part of the picture.
// The painted ranges are a backdrop for a world whose far terrain is missing.
// With the CDLOD mesh the terrain now reaches 4896 units - fully hazed, but
// present - so the real ridges own the horizon and the painted strips would
// only survive as two flat bands peeking between the peaks.  They are kept in
// the source for the Canvas 2D fallback and for the art reference, but the
// WebGL path does not draw them any more.
const MTN_RANGES = [];

function buildRange(w, h, seed, cfg) {
  const c = mkCanvas(w, h);
  const g = c.getContext('2d');
  const img = g.createImageData(w, h);
  const d = img.data;
  // Overlapping triangular peaks, the way the reference plate cuts its ranges:
  // a low ridged fbm silhouette plus a handful of straight-sided summits.
  const nPk = cfg.periods;
  const silhouette = makeFbm(cfg.periods, 3, seed + 5);
  const pkX = new Float32Array(nPk), pkW = new Float32Array(nPk);
  const pkH = new Float32Array(nPk), pkTone = new Float32Array(nPk);
  for (let i = 0; i < nPk; i++) {
    pkX[i] = (i + 0.10 + hash2(i, 11, seed) * 0.80) * w / nPk;
    pkW[i] = (w / nPk) * (0.78 + hash2(i, 23, seed) * 0.74);
    pkH[i] = h * (0.48 + hash2(i, 37, seed) * 0.46);
    pkTone[i] = hash2(i, 53, seed);
  }
  const Hn = new Float32Array(w);
  const owner = new Int16Array(w);
  const sideOf = new Int8Array(w);
  for (let px = 0; px < w; px++) {
    let bestI = -1, bestH = 0, bestSide = 1;
    for (let i = 0; i < nPk; i++) {
      let dx = px - pkX[i];
      if (dx > w * 0.5) dx -= w;
      if (dx < -w * 0.5) dx += w;
      const hh = pkH[i] * (1 - Math.abs(dx) / pkW[i]);
      if (hh > bestH) { bestH = hh; bestI = i; }
    }
    // The valleys never reach the base: a soft ridge keeps the strip filled.
    const rr = h * (0.20 + silhouette((px / w) * cfg.periods, 0.5) * 0.22);
    Hn[px] = Math.min(h * 0.97, Math.max(rr, bestH));
    owner[px] = bestI;
  }
  const mid = cfg.c, dark = cfg.dark;
  const deep = mixc(dark, [0x18, 0x14, 0x22], 0.35);
  const snowShade = mixc(cfg.snow, cfg.shadow, 0.62);
  const snowDot = mixc(cfg.snow, cfg.shadow, 0.86);
  const haze = ENV.sky.haze;
  const snowLineY = h * (1.0 - cfg.snowFrac);
  for (let px = 0; px < w; px++) {
    const top = Math.max(0, h - Math.round(Hn[px]));
    const colH = Math.max(1, h - top);
    // Sunward slope from the silhouette gradient: every peak face keeps one
    // flat tone instead of flickering between owners.
    const rising = Hn[(px + 1) % w] - Hn[(px - 1 + w) % w];
    const litFace = rising >= 0.0;
    for (let y = 0; y < h; y++) {
      const o = (y * w + px) * 4;
      // Rows above the silhouette stay transparent, but they still need a colour:
      // bilinear filtering of the alpha edge would otherwise pull the texture's
      // black (0,0,0) into the ridgeline and print a dark fringe along the
      // whole range - that fringe is what read as a hard band on the horizon.
      const inside = y >= top;
      const depth = inside ? (y - top) / colH : 0;
      let col;
      if (y < snowLineY) {
        col = litFace ? cfg.snow : snowShade;
        // Regular printed dot screen: the shadowed snow carries the reference
        // plate's halftone, the sunward snow stays clean.
        const hx = (px % 5) - 2, hy = (y % 5) - 2;
        if (!litFace && hx * hx + hy * hy <= 2) col = snowDot;
        else if (litFace && ((px + 2) % 7 === 0 && (y + 3) % 7 === 0)) col = snowShade;
      } else {
        col = litFace ? cfg.lit : mid;
        if (!litFace && depth > 0.42) col = dark;
        const slab = Math.floor(depth * 3.0);
        const jitter = hash2(px >> 4, slab * 7, seed + 61) * 0.10 - 0.05;
        col = col.map((v) => clamp(v * (1.0 + jitter), 0, 255));
        if (depth > 0.78) col = mixc(col, deep, 0.45);
      }
      col = mixc(col, haze, cfg.haze * (0.18 + depth * 0.46));
      d[o] = col[0]; d[o + 1] = col[1]; d[o + 2] = col[2]; d[o + 3] = inside ? 255 : 0;
    }
  }
  g.putImageData(img, 0, 0);
  return c;
}


export function createRenderer(out, world, signal) {
  const { terrainHeights, terrainHeightAt, trees, worldImage, waterMask, waveMask, shoalMask } = world;
  const TerrainLOD = createTerrainLOD();
  let gl = null, program = null, vao = null;
  let heightTex = null, worldTex = null, maskTex = null, cloudTex = null, mtnTex = null;
  let renderHeightSampler = null;   // bilinear sampler for the low-passed render field
  let available = false, frames = 0, lastError = '', width = 0, height = 0, cameraAlt = 0;
  let lastView = 'perspective';
  const U = {}, P = {}, T = {};   // U = scene, P = temporal resolve, T = terrain mesh
  const TAA_BLEND = 0.54, TAA_MAX_JUMP = 90, LOG_FAR = Math.log(4201);
  let postProgram = null;
  let sceneTarget = null, histTarget = null, histAlt = null;
  let terrainTarget = null;
  let terrainProgram = null, terrainVAO = null, terrainIndexCount = 0;
  let terrainInstBuffer = null, terrainInstCapacity = 4096;
  let lastNodeCount = 0, lastGlError = 0;
  const viewProj = new Float32Array(16);
  let targetW = 0, targetH = 0, histValid = false, histFrames = 0;
  // Whether the temporal history may accumulate.  A pinned pose turns it off, so
  // the captured frame is the raw scene and does not depend on how many loop
  // frames had elapsed since the pose - that is what makes the regression
  // screenshots reproducible from one session to the next.
  let histAccum = true;
  let prevCam = null, prevFwd = null, prevRight = null, prevUp = null, prevFocal = 0;

  const VS = `#version 300 es
  precision highp float;
  void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
  }`;

  // World-space helpers shared by the terrain mesh pass and the scene pass.
  // One copy only, so the paper-cut look cannot drift between the two.
  const GLSL_COMMON = `
  uniform sampler2D uHeight, uWorld, uSunMap;
  uniform sampler2D uWood;         // shade thrown by the trees, baked over the world
  uniform vec3 uSun, uSkyTop, uSkyMid, uSkyLow, uSkyFringe;
  const float WORLD_SIZE = 1024.0;
  const float FAR_T = 4200.0;
  const float LOG_FAR_T = 8.34284;   // log(FAR_T + 1): keeps 8-bit depth uniform in ratio
  const float PI = 3.14159265359;
  float heightAt(vec2 xy) {
    return texture(uHeight, xy / WORLD_SIZE).r;
  }
  float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
  }
  // Smooth value noise on the world grid, for broad patches of tone.
  float valueNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), f.x),
               mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), f.x), f.y);
  }
  // Slope of the height field around p, averaged over a footprint of +/- S.
  vec3 terrainNormalWide(vec3 p, float S) {
    float hl = heightAt(p.xy - vec2(S, 0.0));
    float hr = heightAt(p.xy + vec2(S, 0.0));
    float hd = heightAt(p.xy - vec2(0.0, S));
    float hu = heightAt(p.xy + vec2(0.0, S));
    return normalize(vec3(hl - hr, hd - hu, 2.0 * S));
  }
  vec3 terrainNormal(vec3 p) { return terrainNormalWide(p, 9.0); }`;

  // Lift the low sunset for readable facets. Match the shadow bake.
  const GLSL_SUN = `
  vec3 pictureSun() {
    vec2 f = uSun.xy / max(length(uSun.xy), 1e-4);
    return vec3(f * 0.891, 0.453);
  }

  // RGB skylight and first bounce, plus warm direct light on exposed faces.
  vec3 illuminate(vec3 albedo, vec3 indirect, float direct) {
    vec3 light = indirect * 0.58 + vec3(0.29, 0.25, 0.19);
    light += vec3(0.50, 0.36, 0.23) * direct;
    vec3 c = albedo * light + indirect * (0.06 - 0.04 * direct);
    // Compress bright snow gently so the lit facets retain their detail.
    return c - 0.64 * max(c - 0.88, 0.0);
  }`;
  // The haze the landscape dissolves into with distance.  Far away the shading
  // slides across the surface every frame, and a far stretch that keeps full
  // contrast flickers; letting it dissolve into the haze stops that, and it is
  // the aerial perspective the reference plate uses.  The ramps start past the
  // mid-field so the warm ground and the near range keep their colour: low
  // ground fogs up first, a far stretch seen edge-on follows, and everything is
  // gone by the far plane.  The terrain and the trees share it, so a wood on a
  // far slope sits in the same air as the slope.
  const GLSL_FOG = `
  float plateFog(float t, float z, float graze) {
    float fog = (1.0 - exp(-t * 0.00030)) * 0.46;
    fog = clamp(fog + exp(-max(z, 0.0) * 0.025) * t * 0.000035, 0.0, 0.95);
    // The far range's flanks are seen edge-on, so their terraces compress into a
    // stripe across the horizon.  Distance alone cannot tell them from the
    // summits standing next to them, but a grazing angle can: fade a surface
    // that is both far and nearly edge-on into the haze.
    fog = clamp(fog + smoothstep(1100.0, 1900.0, t) * smoothstep(0.72, 0.96, graze) * 0.60, 0.0, 0.99);
    return clamp(fog + smoothstep(2200.0, 3600.0, t) * 0.40, 0.0, 0.97);
  }`;

  // Flat, warm foreground facets fade to softer tones at the horizon.
  const GLSL_PLATE = `
  ${GLSL_SUN}
  ${GLSL_FOG}
  /* Shade thrown by the trees.  It is baked once into a world-space footprint
     under the same picture sun, and in the same direction, as a ridge's shade,
     so the map and the first-person views agree on where it falls.  Like the
     plate's shadows it is one flat tone.  It comes in with the tree itself:
     beyond about a thousand units a tree is less than ten pixels tall and its
     footprint is smaller than a pixel, so there the shade would only be a grey
     wash over the ground. */
  float woodShade(vec2 xy, float t) {
    // The floor under a wood comes in with the trees themselves: far away the
    // ground stays plain field, and it darkens as the crowns grow up out of it.
    return smoothstep(0.25, 0.75, texture(uWood, xy / WORLD_SIZE).r) * mix(0.55, 1.0, 1.0 - smoothstep(380.0, 680.0, t));
  }
  // ... a third darker than the ground it falls on, and barely warmer: under
  // the trees the green must stay green, not turn to the umber of a ridge's shade
  vec3 woodTone(vec3 base) { return base * vec3(0.74, 0.68, 0.66); }
  // Bare ground: the colour map's patchwork of ochre, rust and olive,
  // slate-lavender scree where it climbs towards the snow line, sand at the
  // waterline.
  // Broken rock faces and wind-cut snow shelves. The low contrast steps
  // read as blocks of colour even when the surface is close to the camera.
  float outcrop(vec3 p) {
    vec2 q = p.xy + vec2(0.24, -0.31) * p.z;
    return valueNoise(q / 25.0) * 0.7 + valueNoise(q / 9.0) * 0.3;
  }
  vec3 groundBase(vec3 p, float relief, out float alpine) {
    float rock = valueNoise(p.xy / 39.0);
    alpine = smoothstep(65.0, 75.0, p.z + (rock - 0.5) * 32.0 + relief * 16.0);
    float scree = alpine * 0.95;
    vec3 base = mix(texture(uWorld, p.xy / WORLD_SIZE).rgb, vec3(0.62, 0.58, 0.72), scree);
    // Two close tones in broad patches, like sheets of printed paper laid side
    // by side: a big smooth slope near the camera would otherwise be one empty
    // flat colour.
    base *= 0.95 + 0.08 * smoothstep(0.47, 0.53, rock);
    base *= 0.95 + 0.05 * smoothstep(-0.15, -0.11, relief) + 0.055 * smoothstep(0.09, 0.13, relief);
    float beach = 1.0 - smoothstep(2.0, 11.0, p.z);
    return mix(base, vec3(0.88, 0.80, 0.66), beach * 0.9);
  }
  // Shade keeps the hue of what it falls on: umber on the warm ground, violet
  // on the scree.
  vec3 shadeTone(vec3 base, float alpine) {
    return mix(base, mix(vec3(0.36, 0.20, 0.10), vec3(0.33, 0.27, 0.47), alpine), 0.45);
  }
  vec3 groundTone(vec3 base, float alpine, float lam) {
    vec3 c = mix(shadeTone(base, alpine), base, smoothstep(0.19, 0.39, lam));
    c *= 0.93 + 0.07 * smoothstep(0.41, 0.47, lam);
    return mix(c, vec3(1.0, 0.86, 0.66), smoothstep(0.57, 0.66, lam) * 0.20);
  }
  // The snow line, with a slow wander to it.  It sits well up the peaks: on
  // the reference plate only the summits carry snow, the body of each mountain
  // stays lavender rock.
  float snowLine(vec2 xy) {
    return 150.0 + sin(xy.x * 0.021 + 1.3) * 8.0 + sin(xy.y * 0.033 - 0.7) * 5.0
           + sin((xy.x + xy.y) * 0.010) * 7.0;
  }
  // Snow: cream on everything that faces up or towards the light, pale
  // lavender on the lit slopes steep enough to be a flank, violet on the faces
  // turned away.
  vec3 snowTone(vec3 fn, float sw) {
    vec3 snow = vec3(0.56, 0.51, 0.70);
    snow = mix(snow, vec3(0.68, 0.63, 0.79), smoothstep(-0.39, -0.29, sw));
    snow = mix(snow, vec3(0.84, 0.81, 0.89), smoothstep(-0.10, 0.02, sw));
    float cream = max(smoothstep(0.25, 0.36, sw), smoothstep(0.84, 0.91, fn.z) * smoothstep(0.08, 0.15, sw));
    return mix(snow, vec3(0.99, 0.98, 0.96), cream);
  }
  // How much snow a point carries: height above the line, less what a steep
  // face sheds, so the caps reach down the gullies and stop at the cliffs.
  float snowField(vec3 p, float slope, float relief) {
    return smoothstep(-1.8, 1.8, p.z - snowLine(p.xy) - slope * 76.0 + relief * 42.0);
  }
  // The paper-cut facet normal: the downhill azimuth snaps to one of twelve
  // wedges and the steepness to three steps.  'paper' blends between the real
  // normal (0) and the snapped one (1).
  vec3 facetNormal(vec3 n, float paper) {
    const float SECT = 0.5235987756;
    float az = atan(n.y, n.x);
    float azq = mix(az, floor(az / SECT + 0.5) * SECT, paper);
    float hRaw = length(n.xy);
    float hq = mix(hRaw, min(floor(hRaw * 3.0 + 0.5) / 3.0, 0.72), paper);
    return normalize(vec3(cos(azq) * hq, sin(azq) * hq, max(n.z, 0.30)));
  }
  // Preserve broad facets while filtering the snowline and cast-shadow edges.
  vec3 plateTerrain(vec3 p, vec3 rd, float t) {
    float paper = 1.0 - smoothstep(460.0, 1450.0, t);
    vec3 n0 = terrainNormal(p);
    vec3 n = normalize(mix(terrainNormalWide(p, 9.0 + t * 0.045), n0, paper));
    vec3 fn = normalize(mix(n, facetNormal(n, paper), 0.70));
    float graze = 1.0 - abs(dot(rd, n0));
    vec4 field = texture(uSunMap, p.xy / WORLD_SIZE);
    float vis = field.r;
    float light = dot(fn, pictureSun());
    float lam = clamp(0.10 + max(light, 0.0) * 1.05 + fn.z * 0.14, 0.0, 1.0) * mix(0.55, 1.0, vis);
    float alpine;
    float relief = (outcrop(p) - 0.5) * (1.0 - smoothstep(460.0, 1120.0, t));
    vec3 base = groundBase(p, relief, alpine);
    vec3 ground = groundTone(base, alpine, lam);
    float woods = woodShade(p.xy, t);
    ground = mix(ground, woodTone(base), woods);
    vec3 snow = snowTone(fn, light * mix(0.45, 1.0, vis));
    float shelf = smoothstep(-0.05, 0.03, light + relief * 0.8 - 0.51);
    snow *= mix(vec3(0.90, 0.90, 0.97), vec3(1.0, 0.99, 0.98), shelf);
    snow *= 0.955 + 0.045 * smoothstep(-0.14, -0.09, relief);
    vec3 c = mix(ground, snow, snowField(p, 1.0 - n.z, relief));
    float direct = smoothstep(-0.14, 0.74, light) * vis * (1.0 - woods * 0.7);
    c = illuminate(c, field.gba, direct);
    vec3 haze = mix(vec3(0.72, 0.65, 0.77), vec3(1.0, 0.74, 0.56), smoothstep(-0.3, 0.95, dot(rd, uSun)));
    return mix(c, haze, plateFog(t, p.z, graze));
  }`;

  // The CDLOD terrain mesh: one shared grid, one instance per quadtree node.
  // The vertex shader slides the odd vertices of a node onto their even
  // neighbours as the node approaches the outer edge of its level, so two
  // neighbouring levels share the very same edge vertices.  That is what keeps
  // the surface crack-free - and what makes a far ridge keep the same
  // silhouette while the aircraft flies, because the shape is decided by fixed
  // world-space vertices instead of by whatever the ray happened to sample.
  const VS_TERRAIN = `#version 300 es
  precision highp float;
  in vec2 aGrid;      // 0..1 inside the node
  in vec4 aInst;      // node origin x, y, node size, cell size
  uniform mat4 uViewProj;
  uniform vec3 uCam;
  uniform float uGridDim, uLodK;
  uniform sampler2D uHeight;
  const float WORLD_SIZE = 1024.0;
  out vec3 vWorld;
  out float vDist;
  void main() {
    // textureLod, not texture: a vertex shader has no derivatives, and the
    // implicit level is not dependable there.
    // World layout is the game's own: x and y are the ground plane, z is the
    // height.  The camera basis uses the same convention.
    vec2 base = aInst.xy + aGrid * aInst.z;
    float h0 = textureLod(uHeight, base / WORLD_SIZE, 0.0).r;
    float d0 = distance(uCam, vec3(base.x, base.y, h0));
    float cell = aInst.w;
    float low = uLodK * cell * 0.5;
    float high = uLodK * cell;
    float morph = clamp((d0 - low) / (high - low) * 2.0 - 1.0, 0.0, 1.0);
    vec2 frac = fract(aGrid * uGridDim * 0.5) * 2.0 / uGridDim;
    vec2 world = aInst.xy + (aGrid - frac * morph) * aInst.z;
    float h = textureLod(uHeight, world / WORLD_SIZE, 0.0).r;
    vWorld = vec3(world.x, world.y, h);
    vDist = distance(uCam, vWorld);
    gl_Position = uViewProj * vec4(vWorld, 1.0);
  }`;

  const FS_TERRAIN = `#version 300 es
  precision highp float;
  precision highp int;
  uniform vec3 uCam;
  uniform float uTune;      // debug: 1 = height, 2 = normal, 3 = flat
  in vec3 vWorld;
  in float vDist;
  out vec4 outColor;
${GLSL_COMMON}
${GLSL_PLATE}
  void main() {
    vec3 rd = normalize(vWorld - uCam);
    vec3 c = plateTerrain(vWorld, rd, vDist);
    if (uTune > 0.5 && uTune < 1.5) c = vec3(fract(vWorld.z * 0.02), fract(vWorld.z * 0.2), 0.0);
    else if (uTune > 1.5 && uTune < 2.5) c = terrainNormal(vWorld) * 0.5 + 0.5;
    else if (uTune > 2.5 && uTune < 3.5) c = vec3(0.2, 0.9, 0.4);
    else if (uTune > 3.5 && uTune < 4.5) c = vec3(vWorld.z / 300.0);
    else if (uTune > 4.5) c = vec3(heightAt(vWorld.xy) / 300.0);
    // The alpha channel carries the distance, so the scene pass can sort the
    // sea plane and the painted ranges against the terrain.
    float depthCode = clamp(log(max(vDist + 1.0, 1.0)) / LOG_FAR_T, 0.0, 1.0);
    outColor = vec4(clamp(c, 0.0, 1.0), depthCode);
  }`;

  /* ---- trees ---------------------------------------------------------------
     The trees are real geometry, drawn into the terrain target right after the
     ground with the same depth buffer, so ridges hide them and they sort
     against each other for free.  Each kind is a few stacked cones around a
     trunk; its silhouette is one profile (TREE_SHAPES, beside placeTrees),
     shared by the mesh, by the billboards further out, by the baked shade and
     by the Canvas 2D fallback's sprites.  A facet is one flat colour under the
     picture sun, like the paper-cut ground. */
  const TREE_SECT = TAU / TREE_SIDES;
  // A tree shorter than the first of these on screen, in pixels, is one flat
  // tone; it gains its facets between the two.
  const TREE_FLAT_PX = [7, 16];
  const glslNum = x => x.toFixed(4);
  // radius of a cone (or, flat, a prism) at height v, as GLSL
  const glslCone = (b, t, r) => `${glslNum(r)} * clamp((${glslNum(t)} - v) / ${glslNum(t - b)}, 0.0, 1.0) * step(${glslNum(b)}, v)`;
  const glslTrunk = tr => tr ? `${glslNum(tr[2])} * step(v, ${glslNum(tr[1])})` : '0.0';
  const glslKindBranch = k => k === 0 ? '    if (kind < 0.5) {\n' : k === 1 ? '    } else if (kind < 1.5) {\n' : '    } else {\n';
  const NL = String.fromCharCode(10);   // joins the generated lines
  /* The tree's trunk and tiers in the shader, generated from the same table as
     the mesh so the mesh, the billboards and the baked shade cannot drift apart. */
  const GLSL_TREE_PROFILE = `
  // Half-width of the trunk at height v, as a share of the crown radius.
  float treeTrunk(float kind, float v) {
    if (kind < 0.5) return ${glslTrunk(TREE_SHAPES[0].trunk)};
    if (kind < 1.5) return ${glslTrunk(TREE_SHAPES[1].trunk)};
    return ${glslTrunk(TREE_SHAPES[2].trunk)};
  }
  // Normal.z of the cone that draws the silhouette at height v.
  float treeTierNz(float kind, float v) {
    float best = 0.0, nz = 0.5;
${TREE_SHAPES.map((sh, k) => glslKindBranch(k) + sh.tiers.map(t => `      { float q = ${glslCone(t[0], t[1], t[2])}; if (q > best) { best = q; nz = ${glslNum((t[1] - t[0]) / Math.hypot(t[2], t[1] - t[0]))}; } }\n`).join('')).join('')}    }
    return nz;
  }`;
  /* The same tiers as a test for the billboard: is column x (in crown radii)
     covered at height v when the tree is seen from vTilt above the horizontal?
     A tier is its triangle with the near half of its base hung underneath,
     because from above that base closes the notch under the tier above it,
     just as the solid cone does.  Without it a wood of billboards shows the
     ground through every notch, and so looks nothing like the same wood as
     the mesh.  Returns the covering tier's normal.z, or 9 for open air. */
  const glslTierCover = t => `      { const float R = ${glslNum(t[2])}, B = ${glslNum(t[0])}, T = ${glslNum(t[1])};
        if (ax <= R && v <= T - ax * (T - B) / R && v >= B - vTilt * sqrt(max(R * R - ax * ax, 0.0))) best = ${glslNum((t[1] - t[0]) / Math.hypot(t[2], t[1] - t[0]))}; }`;
  const GLSL_TREE_COVER = `
  float treeCover(float kind, float x, float v) {
    float ax = abs(x), best = 9.0;
${TREE_SHAPES.map((sh, k) => glslKindBranch(k) + sh.tiers.map(glslTierCover).join(NL)).join(NL)}    }
    return best;
  }`;

  /* Both vertex shaders hand the fragment shader the same few facts about the
     tree, so one shader colours the mesh and the billboard alike:
       vBlend  the billboard's share of this tree where the two overlap
       vAppear how far this tree has grown out of the ground (0 flat, 1 full)
       vSize   the tree's height on screen, in pixels
       vBear   the bearing from the tree to the eye
       vNarrow how wide the six-sided crown is from there (0.866 face-on, 1 edge-on)
       vTilt   how far above the horizontal the eye is, as a slope */
  const GLSL_TREE_OUT = `
  out vec3 vIndirect;
  out float vBlend;
  out float vAppear;
  out float vSize;
  out float vBear;
  out float vNarrow;
  out float vTilt;`;
  const GLSL_TREE_INST = `    vBlend = aInst2.x;
    vAppear = aInst2.y;
    vBear = atan(uCam.y - aInst0.y, uCam.x - aInst0.x);
    vNarrow = 0.8660254 / cos(mod(vBear - aInst1.y - ${glslNum(TREE_SECT * 0.5)}, ${glslNum(TREE_SECT)}) - ${glslNum(TREE_SECT * 0.5)});
    vSize = aInst0.w * uFocal / max(distance(uCam, aInst0.xyz + vec3(0.0, 0.0, aInst0.w * 0.5)), 1.0);
    vTilt = clamp((uCam.z - aInst0.z) / max(distance(uCam.xy, aInst0.xy), 1.0), 0.0, 0.6);`;

  const VS_TREE = `#version 300 es
  precision highp float;
  in vec3 aPos;        // unit tree: crown radius 1, height 1
  in vec3 aMeta;       // facet azimuth at this vertex, its normal.z, 0 foliage / 1 trunk
  in vec4 aInst0;      // foot x, y, z and height
  in vec4 aInst1;      // crown radius, rotation, tint, kind
  in vec4 aInst2;      // x: billboard share in the change-over, y: how grown this tree is
  uniform mat4 uViewProj;
  uniform vec3 uCam;
  uniform float uFocal;   // focal length in pixels
  uniform sampler2D uSunMap;
  const float WORLD_SIZE = 1024.0;
  out vec3 vWorld;
  out vec3 vTree;      // facet azimuth, normal.z, part
  out vec4 vInst;      // tint, sun visibility at the foot, rotation, kind
  out vec2 vQuad;      // billboards only: -1..1 across, 0..1 up
  out float vDist;
${GLSL_TREE_OUT}
  void main() {
    float c = cos(aInst1.y), s = sin(aInst1.y);
    vec3 local = vec3(aPos.x * c - aPos.y * s, aPos.x * s + aPos.y * c, aPos.z);
    vec3 world = aInst0.xyz + vec3(local.xy * aInst1.x, local.z * aInst0.w);
    vWorld = world;
    vTree = vec3(aMeta.x + aInst1.y, aMeta.y, aMeta.z);
    vec4 field = textureLod(uSunMap, aInst0.xy / WORLD_SIZE, 0.0);
    vInst = vec4(aInst1.z, field.r, aInst1.y, aInst1.w);
    vIndirect = field.gba;
    vQuad = vec2(0.0);
${GLSL_TREE_INST}
    vDist = distance(uCam, world);
    gl_Position = uViewProj * vec4(world, 1.0);
  }`;

  /* The far tree: one upright quad that turns about its foot to face the
     camera, as wide as the crown's hexagon is from that side.  The fragment
     shader prints the same profile and the same facets on it, so the tree
     keeps its look out to the fade - for four vertices instead of over a
     hundred. */
  const VS_TREE_BILL = `#version 300 es
  precision highp float;
  in vec4 aInst0;
  in vec4 aInst1;
  in vec4 aInst2;
  uniform mat4 uViewProj;
  uniform vec3 uCam;
  uniform float uFocal;
  uniform sampler2D uSunMap;
  const float WORLD_SIZE = 1024.0;
  out vec3 vWorld;
  out vec3 vTree;
  out vec4 vInst;
  out vec2 vQuad;
  out float vDist;
${GLSL_TREE_OUT}
  void main() {
    vec2 c = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    vec2 q = c - 1.0;                                  // (-1,-1) (1,-1) (-1,1) (1,1)
    float v = q.y * 0.5 + 0.5;
    vec2 toCam = uCam.xy - aInst0.xy;
    vec2 b = toCam / max(length(toCam), 1e-4);         // from the foot of the tree towards the eye
    vec2 across = vec2(b.y, -b.x);                     // screen-right for this tree
${GLSL_TREE_INST}
    vec3 world = aInst0.xyz + vec3(across * (q.x * aInst1.x * vNarrow), v * aInst0.w);
    vWorld = world;
    vTree = vec3(0.0);
    vec4 field = textureLod(uSunMap, aInst0.xy / WORLD_SIZE, 0.0);
    vInst = vec4(aInst1.z, field.r, aInst1.y, aInst1.w);
    vIndirect = field.gba;
    vQuad = vec2(q.x, v);
    vDist = distance(uCam, world);
    gl_Position = uViewProj * vec4(world, 1.0);
  }`;

  const FS_TREE = `#version 300 es
  precision highp float;
  uniform vec3 uSun;
  uniform float uOverhead, uTune;      // uTune: debug, 1 = flat colour
  in vec3 vWorld;
  in vec3 vTree;
  in vec4 vInst;
  in vec2 vQuad;
  in float vDist;
  in vec3 vIndirect;
  in float vBlend;
  in float vAppear;
  in float vSize;
  in float vBear;
  in float vNarrow;
  in float vTilt;
  out vec4 outColor;
  const float LOG_FAR_T = 8.34284;   // log(FAR_T + 1): keeps 8-bit depth uniform in ratio
  const float SECT = ${glslNum(TREE_SECT)};
  // a tree no taller than this on screen is one flat tone, and gains its facets
  // between the two heights
  const vec2 FLAT_PX = vec2(${TREE_FLAT_PX[0]}, ${TREE_FLAT_PX[1]});
${GLSL_SUN}
${GLSL_FOG}
${GLSL_TREE_PROFILE}
${GLSL_TREE_COVER}
  float bayer2(vec2 a) {
    a = floor(a);
    return fract(a.x * 0.5 + a.y * a.y * 0.75);
  }
  float bayer4(vec2 a) { return bayer2(a * 0.5) * 0.25 + bayer2(a); }
  /* The trees are the darkest green-teal on the plate, as its woods are: three
     flat tones by facet - shade, body, lit - under the same picture sun as the
     ground, so a wood lights up from the same side as the hill it stands on.
     The facet azimuth snaps to the tree's own facet lines, so a whole facet is
     one flat colour, on the mesh and on the billboard alike. */
  vec3 treeTone(float az, float nz, float part) {
    float h = sqrt(max(1.0 - nz * nz, 0.0));
    float lit;
    if (part > 0.5) {
      // the trunk: a thin three-sided prism, two tones
      lit = dot(vec3(cos(az), sin(az), 0.0), pictureSun());
      return mix(vec3(0.17, 0.13, 0.10), vec3(0.26, 0.20, 0.15), step(0.0, lit));
    }
    float f = floor((az - vInst.z) / SECT + 0.5) * SECT + vInst.z;
    lit = dot(vec3(cos(f) * h, sin(f) * h, nz), pictureSun()) * mix(0.55, 1.0, vInst.y);
    // teal to green from tree to tree; a bush is olive
    vec3 body = mix(vec3(0.106, 0.161, 0.165), vec3(0.153, 0.220, 0.157), vInst.x);
    if (vInst.w > 1.5) body = vec3(0.255, 0.294, 0.141);
    vec3 c = body * 0.68;
    c = mix(c, body, step(-0.12, lit));
    c = mix(c, body * 1.42, step(0.42, lit));
    return c;
  }
  void main() {
    float az = vTree.x, nz = vTree.y, part = vTree.z;
    if (vQuad.y > 0.0) {
      // the billboard: test the silhouette, then take its tone from where the
      // column falls round the crown - the same facet, at the same share across
      // it, as the mesh would put there, seen from this tree's own bearing
      float v = vQuad.y, x = vQuad.x * vNarrow;
      az = vBear - asin(clamp(x, -1.0, 1.0));
      float cover = treeCover(vInst.w, x, v);
      if (cover > 5.0) {
        if (abs(x) > treeTrunk(vInst.w, v)) discard;
        part = 1.0;
      } else {
        nz = cover;
        part = 0.0;
      }
    }
    // Where the mesh and the billboard overlap, every pixel takes one or the
    // other by a fixed screen-door pattern: no frame shows a tree change over.
    float door = bayer4(gl_FragCoord.xy);
    if (vQuad.y > 0.0 ? door >= vBlend : door < vBlend) discard;
    vec3 c = treeTone(az, nz, part);
    // A few pixels tall, the facets are narrower than a pixel and only smudge:
    // there the tree is one flat tone, the mean of its facets, so a far wood
    // keeps its tone and reads as separate dark marks instead of a blur.
    float flatTone = (1.0 - part) * (1.0 - smoothstep(FLAT_PX.x, FLAT_PX.y, vSize)) * (1.0 - step(0.5, uOverhead));
    if (flatTone > 0.0) {
      float a = asin(clamp(0.8 * vNarrow, -1.0, 1.0)), nzF = treeTierNz(vInst.w, 0.5);
      vec3 mean = (treeTone(vBear + a, nzF, 0.0) + treeTone(vBear, nzF, 0.0) + treeTone(vBear - a, nzF, 0.0)) / 3.0;
      c = mix(c, mean, flatTone);
    }
    // A young tree is still half the field: lift it towards the grey-green
    // ground it grows out of, so colour arrives with height instead of snapping.
    c = mix(vec3(0.36, 0.40, 0.31), c, smoothstep(0.12, 1.0, vAppear));
    float lit = dot(vec3(cos(az), sin(az), nz), pictureSun());
    c = illuminate(c, vIndirect, vInst.y * smoothstep(-0.2, 0.75, lit));
    if (uTune > 0.5) c = vec3(0.1, 0.9, 0.2);
    // the tactical map is not hazed; the first-person views fog up like the ground
    float fog = uOverhead > 0.5 ? 0.0 : plateFog(vDist, vWorld.z, 0.0);
    float depthCode = clamp(log(max(vDist + 1.0, 1.0)) / LOG_FAR_T, 0.0, 1.0);
    outColor = vec4(mix(c, vec3(0.83, 0.68, 0.70), fog), depthCode);
  }`;

  const FS = `#version 300 es
  precision highp float;
  precision highp int;
  uniform vec2 uResolution;
  uniform vec3 uCam, uForward, uRight, uUp;
  uniform float uFocal, uTime, uOverhead, uMapScale;
  uniform float uNoClouds;   // measurement hook (default set by the renderer)
  uniform sampler2D uMask, uCloud;    // uCloud: footprint of the lens clouds, for the shade on the water
  uniform sampler2D uTerrain;       // CDLOD terrain pass: colour + log distance
  // Flat lens clouds near the camera: two slots each, centre then semi-axes.
  uniform vec4 uLens[${LENS_MAX * 2}];
  uniform int uLensCount;
  uniform float uLensLow;          // how solid the valley lenses are (0 when the aircraft is down among them)
  // Painted distant ranges: (shiftPx, drawH, drawW, unused) + layer distance.
  uniform vec4 uMtnGeoA, uMtnGeoB, uMtnGeoC;
  uniform float uMtnDistA, uMtnDistB, uMtnDistC;
  uniform sampler2D uMtnTexA, uMtnTexB, uMtnTexC;
  uniform float uMtnDbg;   // debug only: 1 = paint range uv linearly
  out vec4 outColor;
${GLSL_COMMON}
${GLSL_PLATE}

  // Cover of the lens clouds above a patch of ground: x = valley lenses,
  // y = high lenses.  They drift with the same wind as the drawn clouds.
  vec2 cloudCover(vec2 xy) {
    vec2 drift = vec2(uTime * 2.70, uTime * 0.99);
    return texture(uCloud, (xy - drift) / WORLD_SIZE).rg;
  }
  // Flat shade under a lens cloud.  Each layer is sampled where its own shadow
  // would fall, so the shade on the water lines up with the cloud above it.
  float cloudShadow(vec3 p) {
    float shade = 0.0;
    if (cloudCover(p.xy + uSun.xy * ((56.0 - p.z) / uSun.z)).x > 0.5) shade = 1.0;
    if (cloudCover(p.xy + uSun.xy * ((330.0 - p.z) / uSun.z)).y > 0.5) shade = 1.0;
    return 1.0 - shade * 0.24;
  }
  // Direction-space sunset. The sky wraps continuously through north.
  vec3 skyColor(vec3 rd) {
    float e = max(rd.z, 0.0);
    vec3 sky = mix(uSkyLow, uSkyMid, smoothstep(0.0, 0.23, e));
    sky = mix(sky, uSkyTop, smoothstep(0.12, 0.58, e));
    float sunDist = length(rd - uSun);
    float glow = exp(-sunDist * sunDist * 4.5);
    sky = mix(sky, vec3(1.0, 0.79, 0.55), glow * 0.62);
    sky += vec3(0.16, 0.13, 0.095) * exp(-sunDist * 12.0);
    float disc = 1.0 - smoothstep(0.027, 0.029, sunDist);
    sky = mix(sky, vec3(1.0, 0.98, 0.83), disc);

    // A distant bank of overlapping, sunlit cloud tops above the ridges.
    vec2 q = normalize(rd.xy + vec2(1e-6)) * 5.0 + uTime * vec2(0.009, 0.003);
    float broad = valueNoise(q);
    float detail = valueNoise(q * 3.7) * 0.036 + valueNoise(q * 11.3) * 0.014;
    float edge = broad * 0.105 + detail - 0.051 - e;
    float rim = 1.0 - smoothstep(0.001, 0.006, edge);
    vec3 distant = mix(vec3(0.83, 0.61, 0.67), uSkyFringe, 0.44 + 0.4 * rim);
    distant += vec3(0.09, 0.08, 0.04) * glow;
    return mix(sky, distant, smoothstep(-0.001, 0.001, edge) * 0.57);
  }
  // The old per-pixel height-field march is gone: the terrain is real
  // geometry now (see VS_TERRAIN), so a ray can no longer step over a far
  // ridge and make the skyline jump from frame to frame.
  /* The reference plate's water: flat tones by depth with hard edges - a navy
     channel, blue mid-water, teal shallows and a cream line on the shore - and
     short dashes of lighter water that are part of the colour map, so they stay
     put on the surface while the aircraft flies. */
  vec3 shadeWater(vec3 p, vec3 rd, float t) {
    // The bed is averaged over a small footprint so the depth bands keep calm
    // edges instead of following every kink of the bilinear height field.
    float bed = heightAt(p.xy) * 0.4 + 0.15 * (heightAt(p.xy + vec2(1.5, 0.0)) + heightAt(p.xy - vec2(1.5, 0.0))
              + heightAt(p.xy + vec2(0.0, 1.5)) + heightAt(p.xy - vec2(0.0, 1.5)));
    float depth = max(-bed, 0.0);
    vec3 mask = texture(uMask, p.xy / WORLD_SIZE).rgb;
    vec3 c = vec3(0.055, 0.165, 0.330);                 // channel
    c = mix(c, vec3(0.090, 0.310, 0.470), 1.0 - smoothstep(6.6, 8.4, depth));
    c = mix(c, vec3(0.165, 0.500, 0.545), 1.0 - smoothstep(2.9, 4.1, depth));
    // dashes: the wave crests of the colour map, brightening as they roll
    float crest = mask.g * (0.42 + 0.35 * sin(uTime * 1.6 - (p.x + p.y) * 0.045));
    c = mix(c, c * 1.45 + vec3(0.08, 0.14, 0.14), crest);
    // sandbars
    c = mix(c, vec3(0.80, 0.72, 0.55), mask.b * 0.9);
    // foam line on the shore
    c = mix(c, vec3(0.93, 0.89, 0.78), 1.0 - smoothstep(0.6, 1.4, depth));
    vec4 field = texture(uSunMap, p.xy / WORLD_SIZE);
    float sun = field.r * cloudShadow(p);
    c = illuminate(c, field.gba, 0.60 * sun);
    // Reflect the horizon at grazing angles. Leave shallow sand and foam visible.
    vec3 reflected = vec3(rd.xy, -rd.z);
    float glint = pow(max(dot(reflected, uSun), 0.0), 54.0);
    float fresnel = pow(1.0 - clamp(-rd.z, 0.0, 1.0), 3.0);
    vec3 sky = mix(uSkyLow, uSkyTop, smoothstep(0.0, 0.56, -rd.z));
    float wet = smoothstep(0.6, 4.0, depth);
    c = mix(c, sky, wet * (0.08 + 0.46 * fresnel) * field.b);
    c += vec3(0.92, 0.53, 0.27) * glint * sun * wet * (0.65 + crest);
    float fog = (1.0 - exp(-t * 0.00030)) * 0.88;
    return mix(c, vec3(0.83, 0.68, 0.70), fog);
  }
  /* Flat lens clouds.  Each lobe is a squashed ellipsoid fixed in the world, so
     it keeps real parallax and hides behind ridges, but it is painted the way
     the reference plate paints a cloud: one flat cream tone, a narrow dusty rim,
     a hard edge.  Returns the entry distance of the nearest lobe, or -1, and
     whether that lobe belongs to a valley lens. */
  float lensHit(vec3 ro, vec3 rd, out vec3 nrm, out float low) {
    float best = -1.0;
    for (int i = 0; i < ${LENS_MAX * 2}; i += 2) {
      if (i >= uLensCount * 2) break;
      vec3 s = uLens[i + 1].xyz;
      vec3 oc = (ro - uLens[i].xyz) / s;
      vec3 od = rd / s;
      float a = dot(od, od);
      float b = dot(oc, od);
      float disc = b * b - a * (dot(oc, oc) - 1.0);
      if (disc < 0.0) continue;
      float t = (-b - sqrt(disc)) / a;
      if (t < 0.0 || (best > 0.0 && t >= best)) continue;
      best = t;
      low = uLens[i].w;
      nrm = (oc + od * t) / s;
    }
    return best;
  }
  // Composite one painted range strip behind whatever the heightfield drew.
  void paintRange(vec2 frag, sampler2D tex, vec4 geo, float dist,
                  inout vec3 scene, inout float sceneT) {
    if (sceneT <= dist) return;
    float horizonY = uResolution.y * 0.5 + uFocal * (uForward.z / uUp.z);
    float baseY = horizonY + uCam.z / dist * uFocal;
    float v = (frag.y - (baseY - geo.y)) / geo.y;
    if (v < 0.0 || v > 1.0) return;
    float u = (frag.x - geo.x) / geo.z;
    if (uMtnDbg > 0.5 && uMtnDbg < 1.5) { scene = vec3(v, fract(u * 4.0) * 0.25, 0.0); sceneT = dist; return; }
    // The sprite is uploaded without UNPACK_FLIP_Y, so its row 0 (the peak line)
    // is texture row 0.  v = 0 is the top of the strip on screen, so the peak
    // line has to be sampled at v = 0 - sampling 1.0 - v draws the whole range
    // upside down and turns it into a flat slab hanging over the horizon.
    vec4 s = texture(tex, vec2(u, v));
    // Debug only (never reached in gameplay): show the sampled strip itself.
    if (uMtnDbg > 1.5) { scene = uMtnDbg > 2.5 ? s.rgb : vec3(s.a); sceneT = dist; return; }
    if (s.a < 0.5) return;
    scene = s.rgb;
    sceneT = dist;
  }
  void main() {
    vec2 frag = vec2(gl_FragCoord.x, uResolution.y - gl_FragCoord.y);
    bool overhead = uOverhead > 0.5;
    vec3 ro = uCam;
    vec3 rd;
    if (overhead) {
      // Keep the map aligned with the cockpit overlay at the finer sample pitch.
      ro.xy += (frag - uResolution * 0.5) / uMapScale;
      rd = vec3(0.0, 0.0, -1.0);
    } else {
      float sx = (frag.x - uResolution.x * 0.5) / uFocal;
      float sy = (uResolution.y * 0.5 - frag.y) / uFocal;
      rd = normalize(uForward + uRight * sx + uUp * sy);
    }
    float waterT = FAR_T + 1.0;
    float terrainT = -1.0;
    bool hitTerrain = false, hitWater = false;
    vec3 terrainCol = vec3(0.0);
    if (overhead) {
      // A vertical ray meets the filtered height field directly.
      float ground = heightAt(ro.xy);
      hitTerrain = ground >= 0.0;
      hitWater = !hitTerrain;
      terrainT = hitTerrain ? ro.z - ground : -1.0;
      waterT = hitWater ? ro.z : FAR_T + 1.0;
    } else {
      // The terrain comes from the CDLOD mesh pass.  Its vertices are fixed in
      // world space, so a far ridge keeps the same silhouette from frame to
      // frame; the ray-march that used to stand here could step over a ridge
      // and make the skyline jump.
      // Sample with the raw framebuffer coordinate: the terrain target is
      // stored bottom-up, like every GL texture.
      vec4 terr = texture(uTerrain, gl_FragCoord.xy / uResolution);
      if (terr.a > 0.0) {
        terrainT = exp(terr.a * LOG_FAR_T) - 1.0;
        terrainT = min(terrainT, FAR_T);
        hitTerrain = terrainT >= 0.0;
        terrainCol = terr.rgb;
      }
      if (rd.z < -0.0001) waterT = -ro.z / rd.z;
      if (waterT < 0.0) waterT = FAR_T + 1.0;
      // Log depth has up to 1.65% rounding error. Resolve the bank against
      // the same height field used for the terrain mesh.
      if (waterT <= FAR_T && waterT < terrainT * 1.017 && heightAt(ro.xy + rd.xy * waterT) < 0.0) { hitTerrain = false; hitWater = true; }
      else hitWater = !hitTerrain && waterT <= FAR_T;
    }
    float sceneT = hitTerrain ? terrainT : (hitWater ? waterT : FAR_T);
    vec3 scene = (hitTerrain || hitWater) ? vec3(0.0) : skyColor(rd);
    // The painted ranges are a backdrop, so they go in first; the world (terrain,
    // water) paints over them wherever it exists.  Painting them last let their
    // solid bodies cover the terrain 1000-1700 units out and turned the whole
    // mid-field into a flat washed-out slab.
    if (!overhead) {
      // Far range first: each nearer strip may paint over the one behind it.
      paintRange(frag, uMtnTexA, uMtnGeoA, uMtnDistA, scene, sceneT);
      paintRange(frag, uMtnTexB, uMtnGeoB, uMtnDistB, scene, sceneT);
      paintRange(frag, uMtnTexC, uMtnGeoC, uMtnDistC, scene, sceneT);
    }
    if (hitTerrain) {
      // The tactical map uses the same light and materials, seen
      // from straight above; the first-person views read the paper-cut
      // landscape already shaded by the mesh pass.
      scene = overhead ? plateTerrain(ro + rd * terrainT, rd, 0.0) : terrainCol;
    } else if (hitWater) {
      scene = shadeWater(ro + rd * waterT, rd, waterT);
    }
    if (overhead) {
      // The trees on the map are the same geometry seen from above, drawn
      // into the terrain target; wherever one was drawn it covers the ground.
      vec4 tree = texture(uTerrain, gl_FragCoord.xy / uResolution);
      if (tree.a > 0.0) scene = tree.rgb;
    }
    // The tactical map stays clear of cloud: seen from straight above, the
    // cloud layer would cover the whole ground.
    float cloudFirst = -1.0;
    if (!overhead && uNoClouds < 0.5) {
      vec3 cn;
      float cl;
      float ct = lensHit(ro, rd, cn, cl);
      if (ct > 0.0 && ct < sceneT) {
        cn = normalize(cn);
        // Lavender undersides, warm tops and a thin sun-facing rim.
        float light = dot(cn, uSun) * 0.45 + cn.z * 0.55;
        vec3 cc = mix(vec3(0.77, 0.59, 0.68), vec3(0.98, 0.78, 0.69),
                      smoothstep(-0.52, -0.12, light));
        cc = mix(cc, vec3(1.0, 0.92, 0.78), smoothstep(0.10, 0.26, light));
        float rim = smoothstep(0.12, 0.65, dot(cn, uSun)) * (1.0 - smoothstep(0.06, 0.33, abs(dot(cn, rd))));
        cc = mix(cc, vec3(1.0, 0.89, 0.73), rim * 0.56);
        vec3 below = texture(uSunMap, (ro.xy + rd.xy * ct) / WORLD_SIZE).gba;
        cc = mix(cc, cc * 0.74 + below * vec3(0.31, 0.19, 0.14), max(-cn.z, 0.0));
        cc = mix(cc, vec3(0.92, 0.69, 0.66), 1.0 - exp(-ct * 0.00045));
        float keep = mix(1.0, uLensLow * 0.86, cl) * smoothstep(34.0, 175.0, ct) * (1.0 - smoothstep(1050.0, 2150.0, ct));
        scene = mix(scene, cc, keep);
        cloudFirst = keep > 0.5 ? ct : -1.0;
      }
    }
    // Sunlit air over distant ridges and the edges of backlit clouds.
    if (!overhead) {
      float scatter = pow(max(dot(rd, uSun), 0.0), 12.0);
      float path = 1.0 - exp(-min(sceneT, cloudFirst > 0.0 ? cloudFirst : FAR_T) * 0.0018);
      scene += (1.0 - scene) * vec3(0.52, 0.31, 0.13) * scatter * path;
    }
    // Alpha carries the pixel depth (log encoded) so the temporal resolve can
    // reproject last frame's samples under a moving camera.
    float sceneDepth = cloudFirst > 0.0 ? cloudFirst : sceneT;
    float depthCode = clamp(log(max(sceneDepth + 1.0, 1.0)) / LOG_FAR_T, 0.0, 1.0);
    outColor = vec4(clamp(scene, 0.0, 1.0), depthCode);
  }`;

  // Temporal resolve: reads the scene target, reprojects last frame's resolved
  // sample with the stored depth, and writes the blended frame plus the history
  // that the next frame will read.
  const FS_POST = `#version 300 es
  precision highp float;
  uniform sampler2D uSceneTex, uHistoryTex;
  uniform vec2 uResolution;
  uniform vec3 uCam, uForward, uRight, uUp;
  uniform vec3 uPrevCam, uPrevForward, uPrevRight, uPrevUp;
  uniform float uFocal, uPrevFocal, uLogFar, uBlend, uOverhead, uTaaClamp, uTaaSharp;
  out vec4 outColor;
  void main() {
    vec2 frag = vec2(gl_FragCoord.x, uResolution.y - gl_FragCoord.y);
    // gl_FragCoord is bottom-origin, exactly like the render-target texel grid;
    // 'frag' is the top-down screen coordinate used by the camera maths.
    vec4 cur = texture(uSceneTex, gl_FragCoord.xy / uResolution);
    float t = exp(cur.a * uLogFar) - 1.0;
    // Four neighbours supply both silhouette coverage and the motion clamp.
    vec2 uv = gl_FragCoord.xy / uResolution;
    vec2 dx = vec2(1.0 / uResolution.x, 0.0), dy = vec2(0.0, 1.0 / uResolution.y);
    vec3 l = texture(uSceneTex, uv - dx).rgb, r = texture(uSceneTex, uv + dx).rgb;
    vec3 b = texture(uSceneTex, uv - dy).rgb, a = texture(uSceneTex, uv + dy).rgb;
    vec3 lo = min(cur.rgb, min(min(l, r), min(b, a)));
    vec3 hi = max(cur.rgb, max(max(l, r), max(b, a)));
    float edge = smoothstep(0.045, 0.22, dot(hi - lo, vec3(0.25, 0.60, 0.15)));
    vec3 color = mix(cur.rgb, (l + r + b + a) * 0.25, 0.45 * edge);
    if (uBlend > 0.001) {
      vec3 rd = normalize(uForward
        + uRight * ((frag.x - uResolution.x * 0.5) / uFocal)
        + uUp * ((uResolution.y * 0.5 - frag.y) / uFocal));
      vec3 p = uCam + rd * t;
      vec3 q = p - uPrevCam;
      float depth = dot(q, uPrevForward);
      if (depth > 1.0) {
        vec2 prevPix = vec2(uResolution.x * 0.5 + dot(q, uPrevRight) / depth * uPrevFocal,
                            uResolution.y * 0.5 - dot(q, uPrevUp) / depth * uPrevFocal);
        if (prevPix.x > 0.5 && prevPix.x < uResolution.x - 0.5 &&
            prevPix.y > 0.5 && prevPix.y < uResolution.y - 0.5) {
          vec2 prevUv = vec2(prevPix.x, uResolution.y - prevPix.y) / uResolution;
          vec3 hist = texture(uHistoryTex, prevUv).rgb;
          if (uTaaClamp > 0.5) hist = clamp(hist, lo, hi);
          // Fast-moving pixels sweep their silhouettes across the screen; a
          // long history there only produces motion ghosts. Reduce the history
          // weight in proportion to how far the reprojection had to travel, so
          // crisp silhouettes keep their edge and calm crests still settle.
          float prevY = uResolution.y - prevPix.y;
          float travel = max(abs(prevPix.x - gl_FragCoord.x), abs(prevY - gl_FragCoord.y));
          // Far pixels barely shift on screen, so their reprojected history is
          // resampled by a fraction of a texel every frame and the repeated
          // bilinear taps haze over a whole valley. Hold less history out there,
          // so the far field keeps its printed detail, while near silhouettes
          // keep the full resolve that steadies their pixel-art dither. The
          // tactical overhead view is left untouched: its map is read for shapes.
          float farHold = uTaaSharp * (1.0 - uOverhead) * smoothstep(350.0, 1300.0, t);
          float holdWeight = uBlend * mix(1.0, 0.45, farHold);
          float historyWeight = holdWeight * clamp(1.0 - (travel - 0.75) * 0.55, 0.10, 1.0);
          color = mix(color, hist, historyWeight);
        }
      }
    }
    outColor = vec4(clamp(color, 0.0, 1.0), 1.0);
  }`;

  function shader(type, source) {
    const s = gl.createShader(type);
    gl.shaderSource(s, source);
    gl.compileShader(s);
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) {
      const log = gl.getShaderInfoLog(s) || 'unknown shader error';
      gl.deleteShader(s);
      throw new Error(log);
    }
    return s;
  }
  function texture2D(unit, internal, format, type, w, h, data, filter) {
    const tex = gl.createTexture();
    gl.activeTexture(gl.TEXTURE0 + unit);
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.REPEAT);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.REPEAT);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, filter);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, filter);
    gl.texImage2D(gl.TEXTURE_2D, 0, internal, w, h, 0, format, type, data);
    return tex;
  }

  /* ---- baked world-space cast shade ---------------------------------------
     The sun and the terrain are both static, so the shade a ridge throws is a
     static function of world position, baked once at start-up.  The probe
     follows the same light the terrain tones are shaded with - the picture sun,
     see pictureSun() in the shader - so light, shade and cast shadow agree.
     Under the real 11.5 degree sun almost every slope sat in shadow.  The
     shade is strongest next to the ridge that throws it and fades with the
     distance to that ridge, which keeps it where the reference plate puts its
     dot screens: at the foot of the slopes. */
  const PICTURE_SUN_ALT = 0.47;             // radians above the horizon
  const SUNMAP_SIZE = 128;                 // 8 world units per texel
  let sunMapTex = null;

  function buildSunMap() {
    const n = SUNMAP_SIZE, cell = WORLD / n;
    const H = new Float32Array(n * n);
    let maxH = -1e9;
    for (let j = 0; j < n; j++) {
      for (let i = 0; i < n; i++) {
        let s = 0;
        for (let b = 0; b < 8; b++) {
          const row = (j * 8 + b) * WORLD + i * 8;
          for (let a = 0; a < 8; a++) s += terrainHeights[row + a];
        }
        H[j * n + i] = s / 64;
        if (H[j * n + i] > maxH) maxH = H[j * n + i];
      }
    }
    const sampleH = (x, y) => {
      const fx = x / cell - 0.5, fy = y / cell - 0.5;
      const x0 = Math.floor(fx), y0 = Math.floor(fy);
      const tx = fx - x0, ty = fy - y0;
      const ix = mod(x0, n), iy = mod(y0, n);
      const jx = (ix + 1) & (n - 1), jy = (iy + 1) & (n - 1);
      const a = H[iy * n + ix], b = H[iy * n + jx], c = H[jy * n + ix], d = H[jy * n + jx];
      return lerp(lerp(a, b, tx), lerp(c, d, tx), ty);
    };
    const sa = Math.cos(PICTURE_SUN_ALT);
    const sx = Math.sin(ENV.sky.sunAz) * sa;
    const sy = -Math.cos(ENV.sky.sunAz) * sa;
    const sz = Math.sin(PICTURE_SUN_ALT);
    const data = new Uint8Array(n * n * 4);
    for (let j = 0; j < n; j++) {
      for (let i = 0; i < n; i++) {
        const x = (i + 0.5) * cell, y = (j + 0.5) * cell;
        const h = Math.max(H[j * n + i], 0);
        let vis = 1, t = 0;
        for (let k = 0; k < 90 && t < 1200; k++) {
          t += Math.max(4, t * 0.09);
          const clearance = h + sz * t + 2.0 - sampleH(x + sx * t, y + sy * t);
          // a ridge in the way: full shade when it is close, none past 320 units
          const lit = 1 - (1 - smoothstep(-6, 6, clearance)) * clamp((320 - t) / 200, 0, 1);
          if (lit < vis) vis = lit;
          if (h + sz * t > maxH) break;        // above every ridge: nothing can shade
        }
        data[(j * n + i) * 4] = Math.round(clamp(vis, 0, 1) * 255);
      }
    }

    // The local horizon splits each sector into visible sky and a reflecting
    // hillside. Weight by projected solid angle and the hill's sun exposure.
    const sky = [0.57, 0.66, 0.94];
    const sunlight = [1.0, 0.79, 0.59];
    const pixels = worldImage.data;
    const sectors = 12;
    const rays = Array.from({ length: sectors }, (_, k) => {
      const angle = TAU * k / sectors;
      return [1, 2, 4, 7, 12, 20, 32].map(r => {
        const x = Math.round(r * Math.cos(angle)), y = Math.round(r * Math.sin(angle));
        return [x, y, (x * x + y * y) * cell * cell];
      });
    });
    for (let i = 0; i < H.length; i++) {
      const x = i % n, y = Math.floor(i / n);
      const indirect = sky.slice();
      for (const ray of rays) {
        let cover = 0, hit = i;
        for (const [dx, dy, d2] of ray) {
          const k = ((y + dy) & (n - 1)) * n + ((x + dx) & (n - 1));
          const rise = H[k] - Math.max(H[i], 0);
          if (rise <= 0) continue;
          const weight = rise * rise / (rise * rise + d2);
          if (weight > cover) { cover = weight; hit = k; }
        }
        if (!cover) continue;
        const at = ((Math.floor(hit / n) * cell + cell / 2) * WORLD + (hit % n) * cell + cell / 2) * 4;
        const exposure = data[hit * 4] / 255;
        for (let c = 0; c < 3; c++) {
          const albedo = H[hit] > 155 ? 0.94 : pixels[at + c] / 255;
          const bounce = albedo * (0.16 * sky[c] + exposure * sunlight[c]);
          indirect[c] += (bounce - sky[c]) * cover / sectors;
        }
      }
      for (let c = 0; c < 3; c++) data[i * 4 + c + 1] = Math.round(Math.min(1, indirect[c]) * 255);
    }
    return data;
  }

  /* Footprint of the lens clouds over one world period: how much cloud stands
     above each patch of ground, valley lenses in red and high lenses in green.
     The water shader walks from a point towards the sun and reads each layer
     where that layer's shadow would fall. */
  function buildCloudShadow() {
    const n = CLOUD_SHADOW_SIZE, data = new Uint8Array(n * n * 4);
    const footprints = LENS_TILE.map(c => lensParts(c, 0, 0));
    for (let j = 0; j < n; j++) {
      for (let i = 0; i < n; i++) {
        const x = (i + 0.5) * WORLD / n, y = (j + 0.5) * WORLD / n;
        const cover = [0, 0];
        for (let k = 0; k < LENS_TILE.length; k++) {
          const c = LENS_TILE[k];
          for (const q of footprints[k]) {
            const dx = mod(x - q.x + WORLD / 2, WORLD) - WORLD / 2;
            const dy = mod(y - q.y + WORLD / 2, WORLD) - WORLD / 2;
            cover[c.low] = Math.max(cover[c.low], 1 - smoothstep(0.78, 1.0, Math.hypot(dx / q.rx, dy / q.ry)));
          }
        }
        data[(j * n + i) * 4] = Math.round(cover[1] * 255);
        data[(j * n + i) * 4 + 1] = Math.round(cover[0] * 255);
        data[(j * n + i) * 4 + 3] = 255;
      }
    }
    return data;
  }

  /* ---- tree data ---- */
  const TREE_CELL = 64;                   // spatial hash: 16 x 16 cells per world period
  const TREE_MESH_DIST = 560;             // real geometry this close, billboards beyond ...
  const TREE_MESH_BLEND = 70;             // ... changing over across this far on either side, pixel by pixel
  const TREE_FADE_NEAR = 2000, TREE_FADE_FAR = 2700;   // where the billboards thin out, tree by tree
  // A tree grows out of the ground over this band as the eye closes in: far off it
  // stands low and washes to grey-green, and it rises to full height as the eye
  // comes inside the band.  It never sinks out of sight, so the far woods stay.
  const TREE_EMERGE_NEAR = 380, TREE_EMERGE_FAR = 680, TREE_EMERGE_LOW = 0.55;
  // Over the last stretch of a tree's own range it sinks back into the ground.
  // Without this the tree was simply not drawn one frame and fully drawn the
  // next - it popped into being at the edge of the woods, one tree at a time.
  const TREE_FADE_BAND = 220;
  const TREE_SHADE_SIZE = 2048;           // half a world unit per texel
  const TREE_STRIDE = 12;                 // x, y, z, h, r, rot, tint, kind, billboard share, grow
  let treeData = null, treeCount = 0;
  let treeCellStart = null, treeCellBound = null;   // per cell: first tree; centre height and bounding radius
  let treeRowMask = null;                 // per row of cells: a bit for every cell that holds a tree
  let treeShadeTex = null;
  let treeProgram = null, billProgram = null, treeVAO = null, billVAO = null;
  let treeMeshBuffer = null, treeBillBuffer = null, treeRange = null;
  let treeInstLoc = null;                 // instance attribute locations of the mesh program
  // instance buckets for one frame, and how many instances each one holds before it has to grow
  let treeMeshInst = null, treeBillInst = null, treeMeshCap = 0, treeBillCap = 0;
  let treeMeshCount = [0, 0, 0], treeBillCount = 0;
  const TR = {}, BR = {};                 // tree and billboard uniform locations
  const treePlanes = new Float32Array(16);
  function growTreeBuckets(mesh) {
    const cap = Math.max(4096, (mesh ? treeMeshCap : treeBillCap) * 2);
    const bytes = cap * TREE_STRIDE * 4;
    if (mesh) {
      treeMeshInst = (treeMeshInst || [0, 0, 0]).map(a => { const b = new Float32Array(cap * TREE_STRIDE); b.set(a); return b; });
      treeMeshCap = cap;
      gl.bindBuffer(gl.ARRAY_BUFFER, treeMeshBuffer);
      gl.bufferData(gl.ARRAY_BUFFER, bytes * 3, gl.DYNAMIC_DRAW);
    } else {
      const b = new Float32Array(cap * TREE_STRIDE);
      if (treeBillInst) b.set(treeBillInst);
      treeBillInst = b;
      treeBillCap = cap;
      gl.bindBuffer(gl.ARRAY_BUFFER, treeBillBuffer);
      gl.bufferData(gl.ARRAY_BUFFER, bytes, gl.DYNAMIC_DRAW);
    }
  }

  /* The shade every tree throws: its silhouette laid along the ground, away
     from the sun, tapering to the tip the way the tree tapers to its top.  A
     union over all trees, half a unit to the texel with four samples each, so
     the terrain shaders can read it as one flat tone with a clean edge. */
  function bakeTreeShade() {
    const n = TREE_SHADE_SIZE, k = n / WORLD;
    const data = new Uint8Array(n * n);
    const sx = -Math.sin(ENV.sky.sunAz), sy = Math.cos(ENV.sky.sunAz);   // along the ground, away from the sun
    for (let i = 0; i < treeCount; i++) {
      const o = i * TREE_STRIDE;
      const x = treeData[o], y = treeData[o + 1], h = treeData[o + 3], r = treeData[o + 4];
      const shape = TREE_SHAPES[treeData[o + 7]];
      const len = h * TREE_SHADOW;
      const x0 = Math.floor((x + Math.min(0, sx * len) - r) * k), x1 = Math.ceil((x + Math.max(0, sx * len) + r) * k);
      const y0 = Math.floor((y + Math.min(0, sy * len) - r) * k), y1 = Math.ceil((y + Math.max(0, sy * len) + r) * k);
      for (let ty = y0; ty <= y1; ty++) {
        for (let tx = x0; tx <= x1; tx++) {
          let cover = 0;
          for (let s = 0; s < 4; s++) {
            const px = (tx + 0.25 + (s & 1) * 0.5) / k - x, py = (ty + 0.25 + (s >> 1) * 0.5) / k - y;
            const along = px * sx + py * sy, across = py * sx - px * sy;
            if (along < -r || along > len) continue;
            if (Math.abs(across) > r * treeProfileAt(shape, clamp(along / len, shape.tiers[0][0], 1))) continue;
            cover++;
          }
          if (!cover) continue;
          const idx = mod(ty, n) * n + mod(tx, n);
          data[idx] = Math.max(data[idx], cover * 64 - 1);
        }
      }
    }
    return data;
  }
  /* Set every tree on the ground that is actually drawn (the renderer's
     low-passed field) and index them by cell for the per-frame cull. */
  function plantTrees(groundAt) {
    const per = WORLD / TREE_CELL, n = trees.length;
    const start = new Uint32Array(per * per + 1);
    for (const t of trees) start[Math.floor(t.y / TREE_CELL) * per + Math.floor(t.x / TREE_CELL) + 1]++;
    for (let c = 0; c < per * per; c++) start[c + 1] += start[c];
    const next = start.slice(0, per * per);
    treeData = new Float32Array(Math.max(1, n) * TREE_STRIDE);
    for (const t of trees) {
      const o = next[Math.floor(t.y / TREE_CELL) * per + Math.floor(t.x / TREE_CELL)]++ * TREE_STRIDE;
      treeData[o] = t.x; treeData[o + 1] = t.y;
      treeData[o + 2] = groundAt(t.x, t.y) - 0.4 - t.h * 0.02;      // set a little way into the slope
      treeData[o + 3] = t.h; treeData[o + 4] = t.r; treeData[o + 5] = t.rot; treeData[o + 6] = t.tint; treeData[o + 7] = t.kind;
    }
    treeCount = n;
    treeCellStart = start;
    treeRowMask = new Uint16Array(per);
    for (const t of trees) treeRowMask[Math.floor(t.y / TREE_CELL)] |= 1 << Math.floor(t.x / TREE_CELL);
    treeCellBound = new Float32Array(per * per * 2);
    for (let c = 0; c < per * per; c++) {
      let lo = Infinity, hi = -Infinity;
      for (let i = start[c]; i < start[c + 1]; i++) {
        const o = i * TREE_STRIDE;
        lo = Math.min(lo, treeData[o + 2]);
        hi = Math.max(hi, treeData[o + 2] + treeData[o + 3]);
      }
      if (lo > hi) { lo = hi = 0; }
      treeCellBound[c * 2] = (lo + hi) * 0.5;
      treeCellBound[c * 2 + 1] = lo === hi ? 0 : Math.hypot(TREE_CELL * 0.5, TREE_CELL * 0.5, (hi - lo) * 0.5) + 1;
    }
  }
  /* One flat-shaded mesh for all three kinds.  Every facet owns its three
     vertices and carries the facet's azimuth, so the fragment shader can snap
     the whole facet to one tone. */
  function buildTreeMesh() {
    const v = [];
    treeRange = TREE_SHAPES.map(sh => {
      const first = v.length / 6;
      const cones = [];
      if (sh.trunk) cones.push({ b: sh.trunk[0], t: sh.trunk[1], r: sh.trunk[2], sides: 3, part: 1 });
      for (const t of sh.tiers) cones.push({ b: t[0], t: t[1], r: t[2], sides: TREE_SIDES, part: 0 });
      for (const c of cones) {
        const nz = c.part ? 0 : (c.t - c.b) / Math.hypot(c.r, c.t - c.b);
        const ring = k => { const a = k * TAU / c.sides; return [Math.cos(a) * c.r, Math.sin(a) * c.r]; };
        for (let k = 0; k < c.sides; k++) {
          const a0 = k * TAU / c.sides, a1 = (k + 1) * TAU / c.sides, am = (a0 + a1) * 0.5;
          const p0 = ring(k), p1 = ring(k + 1);
          if (c.part) {
            // a three-sided prism: two triangles a side
            v.push(p0[0], p0[1], c.t, a0, nz, 1, p0[0], p0[1], c.b, a0, nz, 1, p1[0], p1[1], c.b, a1, nz, 1);
            v.push(p1[0], p1[1], c.t, a1, nz, 1, p0[0], p0[1], c.t, a0, nz, 1, p1[0], p1[1], c.b, a1, nz, 1);
          } else {
            // the side, its apex at the facet's centre azimuth, and the flat
            // underside that closes the tier where it overhangs the one below
            v.push(0, 0, c.t, am, nz, 0, p0[0], p0[1], c.b, a0, nz, 0, p1[0], p1[1], c.b, a1, nz, 0);
            v.push(0, 0, c.b, am, -1, 0, p1[0], p1[1], c.b, a1, -1, 0, p0[0], p0[1], c.b, a0, -1, 0);
          }
        }
      }
      return { first, count: v.length / 6 - first };
    });
    return new Float32Array(v);
  }
  // the three instance attributes: their locations, so a draw can re-point them at its bucket
  const TREE_INST_OFF = { aInst0: 0, aInst1: 16, aInst2: 32 };
  function bindTreeInstances(prog) {
    const loc = {};
    for (const name in TREE_INST_OFF) {
      const a = gl.getAttribLocation(prog, name);
      if (a >= 0) {
        gl.enableVertexAttribArray(a);
        gl.vertexAttribPointer(a, 4, gl.FLOAT, false, TREE_STRIDE * 4, TREE_INST_OFF[name]);
        gl.vertexAttribDivisor(a, 1);
      }
      loc[name] = a;
    }
    return loc;
  }
  /* The trees worth drawing this frame: per 64-unit cell against the distance
     and the view, then per tree by distance - the mesh near the camera, a
     billboard further out, nothing past its own fade distance.  Between the two
     a tree is both at once, each with its share, and the fragment shader shares
     the pixels out.  The change-over and the fade are staggered tree by tree,
     and a far tree grows into place over the last stretch of its range, so the
     woods thin out gradually instead of vanishing on a line across the ground
     or changing over one tree at a time.
     This runs every frame for every copy of the wood in reach, so it allocates
     nothing: the tree's numbers are copied one by one. */
  function packTrees(camX, camY, camZ, fwd, right, up, focal, halfW, halfH, overhead, meshBase) {
    treeMeshCount[0] = treeMeshCount[1] = treeMeshCount[2] = treeBillCount = 0;
    if (!treeCount) return;
    const per = WORLD / TREE_CELL, planes = treePlanes, data = treeData;
    const meshDist = meshBase || TREE_MESH_DIST;
    const meshAt = meshDist * 0.92, meshSpan = meshDist * 0.16;   // the change-over is staggered tree by tree too
    const blend = Math.min(TREE_MESH_BLEND, meshDist * 0.5), blend2 = blend * 2;
    // only the cells whose centre can lie within reach are visited, in each copy of the world
    const reach = (overhead ? Math.hypot(halfW, halfH) : TREE_FADE_FAR) + TREE_CELL;
    const cellLo = off => Math.max(0, Math.floor((-reach - TREE_CELL * 0.5 - off) / TREE_CELL));
    const cellHi = off => Math.min(per - 1, Math.floor((reach - TREE_CELL * 0.5 - off) / TREE_CELL));
    if (!overhead) {
      const kx = halfW / focal, ky = halfH / focal;
      const set = (i, x, y, z) => { const l = Math.hypot(x, y, z) || 1; planes[i * 4] = x / l; planes[i * 4 + 1] = y / l; planes[i * 4 + 2] = z / l; };
      set(0, right[0] + kx * fwd[0], right[1] + kx * fwd[1], right[2] + kx * fwd[2]);
      set(1, -right[0] + kx * fwd[0], -right[1] + kx * fwd[1], -right[2] + kx * fwd[2]);
      set(2, up[0] + ky * fwd[0], up[1] + ky * fwd[1], up[2] + ky * fwd[2]);
      set(3, -up[0] + ky * fwd[0], -up[1] + ky * fwd[1], -up[2] + ky * fwd[2]);
    }
    // The world repeats, so a wood can be in view twice, from two periods.
    const span = overhead ? 1 : Math.ceil(TREE_FADE_FAR / WORLD) + 1;   // world periods to look at around the camera
    for (let ty = -span; ty <= span; ty++) {
      const oy = ty * WORLD - camY, j0 = cellLo(oy), j1 = cellHi(oy);
      if (j1 < j0) continue;
      for (let tx = -span; tx <= span; tx++) {
        const ox = tx * WORLD - camX, i0 = cellLo(ox), i1 = cellHi(ox);
        if (i1 < i0) continue;
        // one bit for every column of cells that can lie in reach, so a row with
        // no tree in those columns is skipped whole: 98 cells in a hundred are empty
        const cols = ((1 << (i1 + 1)) - 1) ^ ((1 << i0) - 1);
        for (let j = j0; j <= j1; j++) {
          const row = treeRowMask[j] & cols;
          if (!row) continue;
          for (let i = i0; i <= i1; i++) {
            if (!(row & (1 << i))) continue;
            const c = j * per + i, a = treeCellStart[c], b = treeCellStart[c + 1];
            const ex = ox + i * TREE_CELL + TREE_CELL * 0.5;
            const ey = oy + j * TREE_CELL + TREE_CELL * 0.5;
            const ez = treeCellBound[c * 2] - camZ, rad = treeCellBound[c * 2 + 1];
            if (overhead) {
              if (Math.abs(ex) > halfW + rad || Math.abs(ey) > halfH + rad) continue;
            } else {
              const rr = TREE_FADE_FAR + rad;
              if (ex * ex + ey * ey + ez * ez > rr * rr) continue;
              let seen = true;
              for (let p = 0; p < 4; p++) {
                if (planes[p * 4] * ex + planes[p * 4 + 1] * ey + planes[p * 4 + 2] * ez < -rad) { seen = false; break; }
              }
              if (!seen) continue;
            }
            for (let n = a; n < b; n++) {
              const o = n * TREE_STRIDE, k = data[o + 7];
              const x = data[o], y = data[o + 1], z = data[o + 2], h = data[o + 3], r = data[o + 4];
              const rot = data[o + 5], tint = data[o + 6];
              let share = 0, grow = 1;            // share: billboard share now; grow: how far out of the ground
              if (!overhead) {
                const dx = ox + x, dy = oy + y, dz = z + h * 0.5 - camZ;
                const far = TREE_FADE_NEAR + (TREE_FADE_FAR - TREE_FADE_NEAR) * tint;
                const d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > far * far) continue;
                const dist = Math.sqrt(d2), at = meshAt + meshSpan * tint;
                share = dist <= at - blend ? 0 : dist >= at + blend ? 1 : (dist - at + blend) / blend2;
                const em = Math.min(1, Math.max(0, (TREE_EMERGE_FAR - dist) / (TREE_EMERGE_FAR - TREE_EMERGE_NEAR)));
                // far trees stand at TREE_EMERGE_LOW of their height, not at nothing:
                // a wood that vanishes at the horizon comes back as a bare field
                grow = TREE_EMERGE_LOW + (1 - TREE_EMERGE_LOW) * em * em * (3.0 - 2.0 * em);
                // and in the last stretch of its own range it sinks back into the
                // ground, so it never pops into being at the edge of the woods
                grow *= Math.min(1, Math.max(0, (far - dist) / TREE_FADE_BAND));
              }
              if (share > 0) {
                if (treeBillCount >= treeBillCap) growTreeBuckets(false);
                const w = treeBillCount++ * TREE_STRIDE, out = treeBillInst;
                out[w] = x; out[w + 1] = y; out[w + 2] = z;
                out[w + 3] = h * grow; out[w + 4] = r * grow;
                out[w + 5] = rot; out[w + 6] = tint; out[w + 7] = k; out[w + 8] = share; out[w + 9] = grow;
              }
              if (share < 1) {
                if (treeMeshCount[k] >= treeMeshCap) growTreeBuckets(true);
                const w = treeMeshCount[k]++ * TREE_STRIDE, out = treeMeshInst[k];
                out[w] = x; out[w + 1] = y; out[w + 2] = z; out[w + 3] = h * grow; out[w + 4] = r * grow;
                out[w + 5] = rot; out[w + 6] = tint; out[w + 7] = k; out[w + 8] = share; out[w + 9] = grow;
              }
            }
          }
        }
      }
    }
  }
  /* Draw this frame's trees into the terrain target (depth test on): the near
     ones as the mesh, one draw per kind, the rest as billboards. */
  function drawTrees(camX, camY, camZ, focal, overhead, tune) {
    const sa = Math.cos(ENV.sky.sunAlt);
    const sunX = Math.sin(ENV.sky.sunAz) * sa, sunY = -Math.cos(ENV.sky.sunAz) * sa, sunZ = Math.sin(ENV.sky.sunAlt);
    const anyMesh = treeMeshCount[0] + treeMeshCount[1] + treeMeshCount[2] > 0;
    gl.activeTexture(gl.TEXTURE4); gl.bindTexture(gl.TEXTURE_2D, sunMapTex);
    if (anyMesh) {
      gl.useProgram(treeProgram);
      gl.bindVertexArray(treeVAO);
      gl.uniformMatrix4fv(TR.uViewProj, false, viewProj);
      gl.uniform3f(TR.uCam, camX, camY, camZ);
      gl.uniform1f(TR.uFocal, focal);
      gl.uniform3f(TR.uSun, sunX, sunY, sunZ);
      gl.uniform1f(TR.uOverhead, overhead ? 1 : 0);
      gl.uniform1f(TR.uTune, tune);
      const stride = TREE_STRIDE * 4, bucket = treeMeshCap * stride, loc = treeInstLoc;
      // Outward facets wind clockwise in this camera convention (right x up = forward),
      // so with clockwise fronts the inside of a crown is never drawn: the eye can
      // pass through a treetop without a wall of foliage flashing across the view.
      gl.enable(gl.CULL_FACE); gl.cullFace(gl.BACK); gl.frontFace(gl.CW);
      gl.bindBuffer(gl.ARRAY_BUFFER, treeMeshBuffer);
      for (let k = 0; k < 3; k++) {
        if (!treeMeshCount[k]) continue;
        const at = k * bucket;
        gl.bufferSubData(gl.ARRAY_BUFFER, at, treeMeshInst[k].subarray(0, treeMeshCount[k] * TREE_STRIDE));
        for (const name in TREE_INST_OFF) {
          if (loc[name] >= 0) gl.vertexAttribPointer(loc[name], 4, gl.FLOAT, false, stride, at + TREE_INST_OFF[name]);
        }
        gl.drawArraysInstanced(gl.TRIANGLES, treeRange[k].first, treeRange[k].count, treeMeshCount[k]);
      }
      gl.disable(gl.CULL_FACE); gl.frontFace(gl.CCW);
    }
    if (treeBillCount) {
      gl.useProgram(billProgram);
      gl.bindVertexArray(billVAO);
      gl.uniformMatrix4fv(BR.uViewProj, false, viewProj);
      gl.uniform3f(BR.uCam, camX, camY, camZ);
      gl.uniform1f(BR.uFocal, focal);
      gl.uniform3f(BR.uSun, sunX, sunY, sunZ);
      gl.uniform1f(BR.uOverhead, overhead ? 1 : 0);
      gl.uniform1f(BR.uTune, tune);
      gl.bindBuffer(gl.ARRAY_BUFFER, treeBillBuffer);
      gl.bufferSubData(gl.ARRAY_BUFFER, 0, treeBillInst.subarray(0, treeBillCount * TREE_STRIDE));
      gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, treeBillCount);
    }
    gl.bindVertexArray(null);
  }
  const lensData = new Float32Array(LENS_MAX * 8);
  let lensCount = 0, lensOff = false;
  /* Collect the cloud lobes worth drawing this frame: the nearest ones inside
     or just outside the frustum.  Overhead there are none - the tactical map
     must stay readable. */
  function packLensClouds(time, camX, camY, camZ, fwd, right, up, focal, halfW, halfH) {
    lensCount = 0;
    lensData.fill(0);
    if (lensOff) return;
    // the same wind the Canvas 2D fallback gives its cloud sprites
    const bx = mod(ENV.wind * time * 0.30, WORLD), by = mod(ENV.wind * time * 0.11, WORLD);
    const near = [];
    for (let ty = -1; ty <= 1; ty++) {
      for (let tx = -1; tx <= 1; tx++) {
        for (const c of LENS_TILE) {
          for (const q of lensParts(c, bx + tx * WORLD, by + ty * WORLD)) {
            const x = q.x, y = q.y;
            const ex = x - camX, ey = y - camY, ez = q.z - camZ;
            const depth = ex * fwd[0] + ey * fwd[1] + ez * fwd[2];
            const bound = Math.max(q.rx, q.ry);
            if (depth < -bound || depth - bound > 2600) continue;
            const sx = ex * right[0] + ey * right[1];
            const sy = ex * up[0] + ey * up[1] + ez * up[2];
            if (Math.abs(sx) > bound + depth * halfW / focal || Math.abs(sy) > bound + depth * halfH / focal) continue;
            near.push({ d: Math.hypot(ex, ey, ez), x, y, z: q.z, rx: q.rx, ry: q.ry, rz: q.rz, low: c.low });
          }
        }
      }
    }
    near.sort((a, b) => a.d - b.d);
    lensCount = Math.min(near.length, LENS_MAX);
    for (let i = 0; i < lensCount; i++) {
      const n = near[i], o = i * 8;
      lensData[o] = n.x; lensData[o + 1] = n.y; lensData[o + 2] = n.z; lensData[o + 3] = n.low;
      lensData[o + 4] = n.rx; lensData[o + 5] = n.ry; lensData[o + 6] = n.rz;
    }
  }
  function init() {
    try {
      gl = out.getContext('webgl2', {
        alpha: false, antialias: false, depth: false, stencil: false,
        preserveDrawingBuffer: true, powerPreference: 'high-performance'
      });
      if (!gl) { lastError = 'WebGL2 unavailable; using Canvas 2D fallback'; available = false; return false; }
      const vs = shader(gl.VERTEX_SHADER, VS), fs = shader(gl.FRAGMENT_SHADER, FS);
      program = gl.createProgram();
      gl.attachShader(program, vs); gl.attachShader(program, fs); gl.linkProgram(program);
      gl.deleteShader(vs); gl.deleteShader(fs);
      if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(program) || 'program link failed');
      gl.useProgram(program);
      vao = gl.createVertexArray(); gl.bindVertexArray(vao);
      ['uResolution','uCam','uForward','uRight','uUp','uSun','uFocal','uTime','uOverhead','uMapScale',
       'uSkyTop','uSkyMid','uSkyLow','uSkyFringe','uHeight','uWorld','uMask','uCloud','uSunMap','uNoClouds',
       'uMtnGeoA','uMtnGeoB','uMtnGeoC','uMtnDistA','uMtnDistB','uMtnDistC','uMtnTexA','uMtnTexB','uMtnTexC',
       'uMtnDbg','uTerrain','uLens','uLensCount','uLensLow','uWood']
        .forEach(name => { U[name] = gl.getUniformLocation(program, name); });
      gl.uniform1i(U.uHeight, 0); gl.uniform1i(U.uWorld, 1);
      gl.uniform1i(U.uMask, 2); gl.uniform1i(U.uCloud, 3);
      gl.uniform1i(U.uSunMap, 4);
      gl.uniform1i(U.uWood, 11);
      gl.uniform1i(U.uMtnTexA, 7); gl.uniform1i(U.uMtnTexB, 8); gl.uniform1i(U.uMtnTexC, 9);
      const pvs = shader(gl.VERTEX_SHADER, VS), pfs = shader(gl.FRAGMENT_SHADER, FS_POST);
      postProgram = gl.createProgram();
      gl.attachShader(postProgram, pvs); gl.attachShader(postProgram, pfs); gl.linkProgram(postProgram);
      gl.deleteShader(pvs); gl.deleteShader(pfs);
      if (!gl.getProgramParameter(postProgram, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(postProgram) || 'post program link failed');
      ['uSceneTex','uHistoryTex','uResolution','uCam','uForward','uRight','uUp','uFocal','uOverhead',
       'uPrevCam','uPrevForward','uPrevRight','uPrevUp','uPrevFocal','uLogFar','uBlend','uTaaClamp','uTaaSharp']
        .forEach(name => { P[name] = gl.getUniformLocation(postProgram, name); });
      gl.useProgram(postProgram);
      gl.uniform1i(P.uSceneTex, 5); gl.uniform1i(P.uHistoryTex, 6);
      gl.useProgram(program);
      // Terrain mesh program: one shared grid, one instance per quadtree node.
      const tvs = shader(gl.VERTEX_SHADER, VS_TERRAIN), tfs = shader(gl.FRAGMENT_SHADER, FS_TERRAIN);
      terrainProgram = gl.createProgram();
      gl.attachShader(terrainProgram, tvs); gl.attachShader(terrainProgram, tfs); gl.linkProgram(terrainProgram);
      gl.deleteShader(tvs); gl.deleteShader(tfs);
      if (!gl.getProgramParameter(terrainProgram, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(terrainProgram) || 'terrain program link failed');
      ['uViewProj','uCam','uGridDim','uLodK','uHeight','uSun','uSkyTop','uSkyMid','uSkyLow','uWorld','uSunMap','uTune','uWood']
        .forEach(name => { T[name] = gl.getUniformLocation(terrainProgram, name); });
      gl.useProgram(terrainProgram);
      gl.uniform1i(T.uHeight, 0);
      gl.uniform1i(T.uWorld, 1);
      gl.uniform1i(T.uSunMap, 4);
      gl.uniform1i(T.uWood, 11);
      // Shared grid: (GRID+1)^2 vertices in 0..1 plus one quad index list.
      terrainVAO = gl.createVertexArray();
      gl.bindVertexArray(terrainVAO);
      const gridData = new Float32Array((TERRAIN_GRID + 1) * (TERRAIN_GRID + 1) * 2);
      for (let y = 0; y <= TERRAIN_GRID; y++) {
        for (let x = 0; x <= TERRAIN_GRID; x++) {
          const o = (y * (TERRAIN_GRID + 1) + x) * 2;
          gridData[o] = x / TERRAIN_GRID;
          gridData[o + 1] = y / TERRAIN_GRID;
        }
      }
      const gridVBO = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, gridVBO);
      gl.bufferData(gl.ARRAY_BUFFER, gridData, gl.STATIC_DRAW);
      const aGrid = gl.getAttribLocation(terrainProgram, 'aGrid');
      gl.enableVertexAttribArray(aGrid);
      gl.vertexAttribPointer(aGrid, 2, gl.FLOAT, false, 0, 0);
      const idx = new Uint16Array(TERRAIN_GRID * TERRAIN_GRID * 6);
      for (let y = 0; y < TERRAIN_GRID; y++) {
        for (let x = 0; x < TERRAIN_GRID; x++) {
          const a = y * (TERRAIN_GRID + 1) + x, b = a + 1, c = a + TERRAIN_GRID + 1, d = c + 1;
          const o = (y * TERRAIN_GRID + x) * 6;
          idx[o] = a; idx[o + 1] = b; idx[o + 2] = c;
          idx[o + 3] = b; idx[o + 4] = d; idx[o + 5] = c;
        }
      }
      const ibo = gl.createBuffer();
      gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, ibo);
      gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, idx, gl.STATIC_DRAW);
      terrainIndexCount = idx.length;
      terrainInstBuffer = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, terrainInstBuffer);
      gl.bufferData(gl.ARRAY_BUFFER, 4096 * 4 * 4, gl.DYNAMIC_DRAW);
      const aInst = gl.getAttribLocation(terrainProgram, 'aInst');
      gl.enableVertexAttribArray(aInst);
      gl.vertexAttribPointer(aInst, 4, gl.FLOAT, false, 0, 0);
      gl.vertexAttribDivisor(aInst, 1);
      gl.bindVertexArray(null);
      gl.useProgram(program);
      // Render-only low-pass copy of the terrain.  Collision keeps every crest,
      // but the shaded silhouette gets the broader ridges of the reference so a
      // fraction-of-a-pixel camera move cannot flash a needle peak on and off.
      const renderHeights = new Float32Array(WORLD * WORLD);
      {
        const tmp = new Float32Array(WORLD * WORLD);
        const blur = (src, dst, horizontal) => {
          const R = 2, span = 2 * R + 1;
          for (let y = 0; y < WORLD; y++) {
            const row = y * WORLD;
            for (let x = 0; x < WORLD; x++) {
              let sum = 0;
              for (let k = -R; k <= R; k++) {
                const sx = horizontal ? row + ((x + k + WORLD) % WORLD) : ((y + k + WORLD) % WORLD) * WORLD + x;
                sum += src[sx];
              }
              dst[row + x] = sum / span;
            }
          }
        };
        let cur = terrainHeights;
        // Pass count is read at boot so probes can sweep it; gameplay uses 6.
        const passes = Number.isFinite(Number(window.__duskBlurPasses)) ? Math.max(1, Math.floor(Number(window.__duskBlurPasses))) : 2;
        for (let i = 0; i < passes; i++) {
          blur(cur, tmp, true);
          blur(tmp, renderHeights, false);
          cur = renderHeights;
        }
      }
      // The simulation can use the same low-passed field as the picture, so a
      // sub-texel needle in the collision field cannot move the camera.
      renderHeightSampler = (x, y) => {
        const sx = x - 0.5, sy = y - 0.5;
        const x0 = Math.floor(sx), y0 = Math.floor(sy);
        const fx = sx - x0, fy = sy - y0;
        const ix = mod(x0, WORLD), iy = mod(y0, WORLD);
        const jx = (ix + 1) & (WORLD - 1), jy = (iy + 1) & (WORLD - 1);
        const a = renderHeights[iy * WORLD + ix], b = renderHeights[iy * WORLD + jx];
        const c = renderHeights[jy * WORLD + ix], d = renderHeights[jy * WORLD + jx];
        return lerp(lerp(a, b, fx), lerp(c, d, fx), fy);
      };
      heightTex = texture2D(0, gl.R16F, gl.RED, gl.FLOAT, WORLD, WORLD, renderHeights, gl.LINEAR);
      // The quadtree needs a height range per node; the min/max pyramid gives
      // it in constant time instead of walking the field for every node.
      TerrainLOD.build(renderHeights);
      // The trees stand on this low-passed field - the ground that is drawn -
      // and their shade is one static texture over it.
      plantTrees(renderHeightSampler);
      treeShadeTex = texture2D(11, gl.R8, gl.RED, gl.UNSIGNED_BYTE,
                               TREE_SHADE_SIZE, TREE_SHADE_SIZE, bakeTreeShade(), gl.LINEAR);
      // mipmaps: far ground minifies the footprints to less than a texel
      gl.bindTexture(gl.TEXTURE_2D, treeShadeTex);
      gl.generateMipmap(gl.TEXTURE_2D);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
      // Tree programs: the mesh and the billboard share one fragment shader.
      const treeFS = shader(gl.FRAGMENT_SHADER, FS_TREE);
      const treeProg = (vsSource, names, holder) => {
        const vs = shader(gl.VERTEX_SHADER, vsSource);
        const p = gl.createProgram();
        gl.attachShader(p, vs); gl.attachShader(p, treeFS); gl.linkProgram(p);
        gl.deleteShader(vs);
        if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(p) || 'tree program link failed');
        names.forEach(name => { holder[name] = gl.getUniformLocation(p, name); });
        gl.useProgram(p);
        gl.uniform1i(holder.uSunMap, 4);
        return p;
      };
      treeProgram = treeProg(VS_TREE, ['uViewProj', 'uCam', 'uFocal', 'uSun', 'uSunMap', 'uOverhead', 'uTune'], TR);
      billProgram = treeProg(VS_TREE_BILL, ['uViewProj', 'uCam', 'uFocal', 'uSun', 'uSunMap', 'uOverhead', 'uTune'], BR);
      gl.deleteShader(treeFS);
      const meshVBO = gl.createBuffer();
      treeVAO = gl.createVertexArray();
      gl.bindVertexArray(treeVAO);
      gl.bindBuffer(gl.ARRAY_BUFFER, meshVBO);
      gl.bufferData(gl.ARRAY_BUFFER, buildTreeMesh(), gl.STATIC_DRAW);
      const aPos = gl.getAttribLocation(treeProgram, 'aPos'), aMeta = gl.getAttribLocation(treeProgram, 'aMeta');
      if (aPos >= 0) { gl.enableVertexAttribArray(aPos); gl.vertexAttribPointer(aPos, 3, gl.FLOAT, false, 24, 0); }
      if (aMeta >= 0) { gl.enableVertexAttribArray(aMeta); gl.vertexAttribPointer(aMeta, 3, gl.FLOAT, false, 24, 12); }
      treeMeshBuffer = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, treeMeshBuffer);
      treeInstLoc = bindTreeInstances(treeProgram);
      billVAO = gl.createVertexArray();
      gl.bindVertexArray(billVAO);
      treeBillBuffer = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, treeBillBuffer);
      bindTreeInstances(billProgram);
      gl.bindVertexArray(null);
      growTreeBuckets(true);
      growTreeBuckets(false);
      gl.useProgram(program);
      worldTex = texture2D(1, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, WORLD, WORLD, worldImage, gl.LINEAR);
      // The colour map carries the terraced contour bands.  Without mipmaps the
      // far terrain, seen edge-on at the horizon, minifies them into horizontal
      // stripes - a hard band of moire right across the sky.  Mipmaps average
      // the bands away and leave a smooth far plain.
      gl.bindTexture(gl.TEXTURE_2D, worldTex);
      gl.generateMipmap(gl.TEXTURE_2D);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
      const masks = new Uint8Array(WORLD * WORLD * 4);
      for (let i = 0; i < WORLD * WORLD; i++) {
        masks[i * 4] = waterMask[i] * 255;
        masks[i * 4 + 1] = waveMask[i] * 255;
        masks[i * 4 + 2] = shoalMask[i] * 255;
        masks[i * 4 + 3] = 255;
      }
      maskTex = texture2D(2, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, WORLD, WORLD, masks, gl.LINEAR);
      gl.generateMipmap(gl.TEXTURE_2D);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
      // Red stores sunlight visibility. GBA carry the RGB indirect light.
      sunMapTex = texture2D(4, gl.RGBA8, gl.RGBA, gl.UNSIGNED_BYTE,
                            SUNMAP_SIZE, SUNMAP_SIZE, buildSunMap(), gl.LINEAR);
      cloudTex = texture2D(3, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE,
                           CLOUD_SHADOW_SIZE, CLOUD_SHADOW_SIZE, buildCloudShadow(), gl.LINEAR);
      // Painted horizon strips, one per range layer.  The scene shader samples
      // them behind the heightfield so the far view matches the reference art.
      mtnTex = MTN_RANGES.map((cfg, i) =>
        texture2D(7 + i, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, 2048, 160,
                  buildRange(2048, 160, cfg.seed, cfg), gl.LINEAR));
      const error = gl.getError();
      if (error !== gl.NO_ERROR) throw new Error('WebGL texture setup error 0x' + error.toString(16));
      available = true; lastError = '';
      out.addEventListener('webglcontextlost', ev => {
        ev.preventDefault(); available = false; lastError = 'WebGL context lost; using Canvas 2D fallback';
      }, { signal });
      return true;
    } catch (err) {
      lastError = String(err && err.message || err);
      available = false;
      out.style.display = 'none';
      console.error('DUSK PATROL WebGL2:', lastError);
      return false;
    }
  }
  function makeTarget(w, h, filter) {
    const tex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, w, h, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, filter);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, filter);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    const fbo = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
    const status = gl.checkFramebufferStatus(gl.FRAMEBUFFER);
    if (status !== gl.FRAMEBUFFER_COMPLETE) throw new Error('framebuffer incomplete 0x' + status.toString(16));
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    return { tex, fbo };
  }
  // The terrain mesh needs a depth buffer of its own: mountains must hide the
  // mountains behind them before the scene pass ever sees them.
  function makeTerrainTarget(w, h) {
    const tex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, w, h, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    const depth = gl.createRenderbuffer();
    gl.bindRenderbuffer(gl.RENDERBUFFER, depth);
    gl.renderbufferStorage(gl.RENDERBUFFER, gl.DEPTH_COMPONENT24, w, h);
    const fbo = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
    gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.RENDERBUFFER, depth);
    const status = gl.checkFramebufferStatus(gl.FRAMEBUFFER);
    if (status !== gl.FRAMEBUFFER_COMPLETE) throw new Error('terrain framebuffer incomplete 0x' + status.toString(16));
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    return { tex, fbo, depth };
  }
  function ensureTargets(w, h) {
    if (!gl || !postProgram || w <= 0 || h <= 0) return;
    if (sceneTarget && targetW === w && targetH === h) return;
    if (sceneTarget) {
      gl.deleteTexture(sceneTarget.tex); gl.deleteFramebuffer(sceneTarget.fbo);
      gl.deleteTexture(histTarget.tex); gl.deleteFramebuffer(histTarget.fbo);
      gl.deleteTexture(histAlt.tex); gl.deleteFramebuffer(histAlt.fbo);
      if (terrainTarget) {
        gl.deleteTexture(terrainTarget.tex); gl.deleteFramebuffer(terrainTarget.fbo);
        gl.deleteRenderbuffer(terrainTarget.depth);
      }
    }
    sceneTarget = makeTarget(w, h, gl.NEAREST);
    histTarget = makeTarget(w, h, gl.LINEAR);
    histAlt = makeTarget(w, h, gl.LINEAR);
    terrainTarget = makeTerrainTarget(w, h);
    targetW = w; targetH = h;
    histValid = false; prevCam = null;
    gl.viewport(0, 0, w, h);
  }
  function resetHistory(keep) { histValid = false; histAccum = !!keep; }
  const scale = 2;
  function resize(w, h) {
    width = w * scale; height = h * scale;
    if (!gl) return;
    out.width = width; out.height = height;
    ensureTargets(width, height);
    gl.viewport(0, 0, width, height);
  }
  function hide() { out.style.display = 'none'; }
  // View-projection for the terrain mesh.  It matches the ray set-up of the
  // scene pass exactly: a world point P is seen at
  //   screenX = W/2 + focal * dot(P-cam, right) / dot(P-cam, forward)
  // so the mesh and the sky agree on where a ridge sits on screen.
  function buildViewProj(out, camX, camY, camZ, fwd, right, up, focal, W, H, near, far) {
    // z_view points forward, so the depth row is written for that convention:
    // ndc.z = A + B/z with A = (far+near)/(far-near) and B = -2*far*near/(far-near),
    // which puts the near plane at -1 and the far plane at +1.
    const A = (far + near) / (far - near), B = -(2 * far * near) / (far - near);
    const P = [2 * focal / W, 0, 0, 0,
               0, 2 * focal / H, 0, 0,
               0, 0, A, B,
               0, 0, 1, 0];
    const V = [right[0], right[1], right[2], -(right[0] * camX + right[1] * camY + right[2] * camZ),
               up[0], up[1], up[2], -(up[0] * camX + up[1] * camY + up[2] * camZ),
               fwd[0], fwd[1], fwd[2], -(fwd[0] * camX + fwd[1] * camY + fwd[2] * camZ),
               0, 0, 0, 1];
    for (let c = 0; c < 4; c++) {
      for (let r = 0; r < 4; r++) {
        let s = 0;
        for (let k = 0; k < 4; k++) s += P[r * 4 + k] * V[k * 4 + c];
        out[c * 4 + r] = s;
      }
    }
  }
  // The tactical map's projection: straight down, one internal pixel to the
  // world unit, the same as the parallel rays of the scene pass's overhead
  // branch, so a tree on the map covers exactly the ground it stands on.
  function buildOrtho(out, camX, camY, camZ, W, H) {
    out.fill(0);
    out[0] = 2 / W;  out[12] = -camX * 2 / W;
    out[5] = -2 / H; out[13] = camY * 2 / H;
    out[10] = -2 / camZ; out[14] = 1;      // depth runs from the eye (z = camZ) down to sea level
    out[15] = 1;
  }
  function render(time, camX, camY, camAlt, yaw, pitch, focal, overhead = false, roll = 0) {
    if (!available || !gl || !program) return false;
    try {
      focal *= scale;
      out.style.display = 'block';
      if (!sceneTarget) ensureTargets(width, height);
      if (!sceneTarget || !postProgram || !terrainTarget) return false;
      const cp = Math.cos(pitch), sp = Math.sin(pitch);
      const sy = Math.sin(yaw), cy = Math.cos(yaw);
      // Lift the eye over the *drawn* (low-passed) surface, not the collision
      // heights: the broader ridge can be cleared smoothly instead of stepping.
      const safeAlt = Math.max(2, camAlt, renderHeightAt(camX, camY) + 3);
      cameraAlt = safeAlt;
      const fwdX = sy * cp, fwdY = -cy * cp, fwdZ = -sp;
      const upX = sy * sp, upY = -cy * sp, upZ = cp;
      // A barrel roll turns the jet about its own fore-and-aft axis.  In the
      // cockpit the camera is bolted to the jet, so the whole world turns with
      // the pilot: roll the camera's right/up basis about the line of sight.
      const cr = Math.cos(roll), sr = Math.sin(roll);
      const sa2 = Math.cos(ENV.sky.sunAlt);
      const fwd = [fwdX, fwdY, fwdZ];
      const right0 = [cy, sy, 0], up0 = [upX, upY, upZ];
      const right = [
        right0[0] * cr + up0[0] * sr,
        right0[1] * cr + up0[1] * sr,
        right0[2] * cr + up0[2] * sr];
      const up = [
        up0[0] * cr - right0[0] * sr,
        up0[1] * cr - right0[1] * sr,
        up0[2] * cr - right0[2] * sr];
      const sa = sa2;
      // Debug tuning hooks, never used by gameplay: window.__duskTune may override
      // the cloud switch, the number of terrain light bands and the tree colour.
      const tune = window.__duskTune || {};
      // 0) terrain mesh (CDLOD): real geometry with fixed world-space vertices,
      // drawn into its own target so the scene pass can sort sea, haze and the
      // painted ranges against it.  The trees go in on top of it, in the same
      // depth buffer.
      let nodes = 0;
      gl.bindFramebuffer(gl.FRAMEBUFFER, terrainTarget.fbo);
      gl.viewport(0, 0, width, height);
      gl.clearColor(0, 0, 0, 0);
      gl.clearDepth(1);
      gl.enable(gl.DEPTH_TEST);
      gl.depthFunc(gl.LESS);
      gl.depthMask(true);
      gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
      gl.activeTexture(gl.TEXTURE11); gl.bindTexture(gl.TEXTURE_2D, treeShadeTex);
      if (!overhead) {
        nodes = TerrainLOD.select(camX, camY, safeAlt, { fwd, right, up, focal },
                                  width * 0.5, height * 0.5);
        buildViewProj(viewProj, camX, camY, safeAlt, fwd, right, up, focal, width, height, 1.0, 6000);
        if (nodes > 0) {
          gl.useProgram(terrainProgram);
          gl.bindVertexArray(terrainVAO);
          gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, heightTex);
          gl.activeTexture(gl.TEXTURE1); gl.bindTexture(gl.TEXTURE_2D, worldTex);
          gl.activeTexture(gl.TEXTURE4); gl.bindTexture(gl.TEXTURE_2D, sunMapTex);
          gl.uniformMatrix4fv(T.uViewProj, false, viewProj);
          gl.uniform3f(T.uCam, camX, camY, safeAlt);
          gl.uniform3f(T.uSun, Math.sin(ENV.sky.sunAz) * sa, -Math.cos(ENV.sky.sunAz) * sa, Math.sin(ENV.sky.sunAlt));
          gl.uniform1f(T.uGridDim, TERRAIN_GRID);
          gl.uniform1f(T.uLodK, TERRAIN_LOD_K);
          gl.uniform1f(T.uTune, (window.__duskTune || {}).terrainTune || 0);
          const data = TerrainLOD.data();
          if (nodes * 4 > terrainInstCapacity) {
            terrainInstCapacity = Math.max(nodes * 4, terrainInstCapacity * 2);
            gl.bindBuffer(gl.ARRAY_BUFFER, terrainInstBuffer);
            gl.bufferData(gl.ARRAY_BUFFER, terrainInstCapacity * 4, gl.DYNAMIC_DRAW);
          }
          gl.bindBuffer(gl.ARRAY_BUFFER, terrainInstBuffer);
          gl.bufferSubData(gl.ARRAY_BUFFER, 0, data.subarray(0, nodes * 4));
          gl.drawElementsInstanced(gl.TRIANGLES, terrainIndexCount, gl.UNSIGNED_SHORT, 0, nodes);
        }
        lastNodeCount = nodes;
      } else {
        // The tactical map has no ground mesh (the scene pass finds the ground
        // analytically), but its trees are the same geometry seen from above.
        buildOrtho(viewProj, camX, camY, safeAlt, width / scale, height / scale);
      }
      // 0b) the trees: near ones as the mesh, far ones as billboards, both where they change over
      const halfView = overhead ? 0.5 / scale : 0.5;
      packTrees(camX, camY, safeAlt, fwd, right, up, focal, width * halfView, height * halfView, overhead, tune.treeMeshDist);
      drawTrees(camX, camY, safeAlt, focal, overhead, tune.treeTune || 0);
      const glErr = gl.getError();
      if (glErr !== gl.NO_ERROR) lastGlError = glErr;
      // 1) scene into an offscreen colour target whose alpha carries depth
      gl.bindFramebuffer(gl.FRAMEBUFFER, sceneTarget.fbo);
      gl.viewport(0, 0, width, height);
      gl.disable(gl.DEPTH_TEST);
      gl.depthMask(false);
      gl.useProgram(program); gl.bindVertexArray(vao);
      gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, heightTex);
      gl.activeTexture(gl.TEXTURE1); gl.bindTexture(gl.TEXTURE_2D, worldTex);
      gl.activeTexture(gl.TEXTURE2); gl.bindTexture(gl.TEXTURE_2D, maskTex);
      gl.activeTexture(gl.TEXTURE3); gl.bindTexture(gl.TEXTURE_2D, cloudTex);
      gl.activeTexture(gl.TEXTURE4); gl.bindTexture(gl.TEXTURE_2D, sunMapTex);
      gl.activeTexture(gl.TEXTURE10); gl.bindTexture(gl.TEXTURE_2D, terrainTarget.tex);
      gl.uniform1i(U.uTerrain, 10);
      gl.uniform2f(U.uResolution, width, height);
      gl.uniform3f(U.uCam, camX, camY, safeAlt);
      gl.uniform3f(U.uForward, fwd[0], fwd[1], fwd[2]);
      gl.uniform3f(U.uRight, right[0], right[1], right[2]);
      gl.uniform3f(U.uUp, up[0], up[1], up[2]);
      gl.uniform3f(U.uSun, Math.sin(ENV.sky.sunAz) * sa, -Math.cos(ENV.sky.sunAz) * sa, Math.sin(ENV.sky.sunAlt));
      // The sky gradient comes from ENV.sky so the WebGL world and the Canvas 2D
      // fallback share one palette.
      const sky = ENV.sky;
      gl.uniform3f(U.uSkyTop, sky.top[0] / 255, sky.top[1] / 255, sky.top[2] / 255);
      gl.uniform3f(U.uSkyMid, sky.mid[0] / 255, sky.mid[1] / 255, sky.mid[2] / 255);
      gl.uniform3f(U.uSkyLow, sky.low[0] / 255, sky.low[1] / 255, sky.low[2] / 255);
      gl.uniform3f(U.uSkyFringe, sky.fringe[0] / 255, sky.fringe[1] / 255, sky.fringe[2] / 255);
      gl.uniform1f(U.uFocal, focal); gl.uniform1f(U.uTime, time);
      gl.uniform1f(U.uOverhead, overhead ? 1 : 0);
      gl.uniform1f(U.uMapScale, scale);
      gl.uniform1f(U.uNoClouds, tune.noClouds ? 1 : 0);
      lensOff = !!tune.noClouds;
      // Flat lens clouds: the ones near the camera, nearest first.
      if (!overhead) {
        packLensClouds(time, camX, camY, safeAlt, fwd, right, up, focal, width * 0.5, height * 0.5);
        gl.uniform4fv(U.uLens, lensData);
      }
      gl.uniform1i(U.uLensCount, overhead ? 0 : lensCount);
      gl.uniform1f(U.uLensLow, smoothstep(72, 112, safeAlt));
      gl.uniform1f(U.uMtnDbg, tune.mtnDbg || 0);
      // Distant ranges: parallax shift only; the shader derives the horizon row
      // and the base offset from the camera basis, altitude and layer distance.
      if (mtnTex) {
        // One slot per painted layer; unused slots are pushed out of range so
        // the shader skips them.
        const geoU = [U.uMtnGeoA, U.uMtnGeoB, U.uMtnGeoC];
        const distU = [U.uMtnDistA, U.uMtnDistB, U.uMtnDistC];
        const noRanges = tune.noRanges ? 1e9 : 0;
        for (let i = 0; i < 3; i++) {
          const cfg = MTN_RANGES[i];
          if (!cfg) { gl.uniform1f(distU[i], 1e9); continue; }
          const shift = layerShift(cfg.az, cfg.dist, camX, camY, yaw, focal);
          gl.uniform4f(geoU[i], shift, cfg.drawH, cfg.drawW, 0);
          gl.uniform1f(distU[i], noRanges || cfg.dist);
        }
      }
      gl.drawArrays(gl.TRIANGLES, 0, 3);
      // 2) temporal resolve against the previous frame, written into the free
      // history target and then blitted to the visible canvas.
      const jump = prevCam ? Math.hypot(camX - prevCam[0], camY - prevCam[1], safeAlt - prevCam[2]) : Infinity;
      const keepHistory = !overhead && lastView === 'perspective' && histAccum && histValid && jump < TAA_MAX_JUMP && Math.abs(focal - prevFocal) < 12;
      gl.bindFramebuffer(gl.FRAMEBUFFER, histTarget.fbo);
      gl.viewport(0, 0, width, height);
      gl.useProgram(postProgram); gl.bindVertexArray(vao);
      gl.activeTexture(gl.TEXTURE5); gl.bindTexture(gl.TEXTURE_2D, sceneTarget.tex);
      gl.activeTexture(gl.TEXTURE6); gl.bindTexture(gl.TEXTURE_2D, keepHistory ? histAlt.tex : sceneTarget.tex);
      gl.uniform1i(P.uSceneTex, 5); gl.uniform1i(P.uHistoryTex, 6);
      gl.uniform2f(P.uResolution, width, height);
      gl.uniform3f(P.uCam, camX, camY, safeAlt);
      gl.uniform3f(P.uForward, fwdX, fwdY, fwdZ);
      gl.uniform3fv(P.uRight, right);
      gl.uniform3fv(P.uUp, up);
      gl.uniform1f(P.uFocal, focal);
      gl.uniform1f(P.uOverhead, overhead ? 1 : 0);
      gl.uniform1f(P.uLogFar, LOG_FAR);
      if (keepHistory) {
        gl.uniform3f(P.uPrevCam, prevCam[0], prevCam[1], prevCam[2]);
        gl.uniform3f(P.uPrevForward, prevFwd[0], prevFwd[1], prevFwd[2]);
        gl.uniform3f(P.uPrevRight, prevRight[0], prevRight[1], prevRight[2]);
        gl.uniform3f(P.uPrevUp, prevUp[0], prevUp[1], prevUp[2]);
        gl.uniform1f(P.uPrevFocal, prevFocal);
        // Measurement hooks (gameplay uses TAA_BLEND and clamping):
        // window.__duskTune.taaBlend / taaClamp let probes sweep the resolve.
        const blend = tune.taaBlend === undefined ? TAA_BLEND : tune.taaBlend;
        gl.uniform1f(P.uBlend, blend);
        gl.uniform1f(P.uTaaClamp, tune.taaClamp === false ? 0 : 1);
        gl.uniform1f(P.uTaaSharp, tune.taaSharp === undefined ? 1 : tune.taaSharp);
      } else {
        gl.uniform1f(P.uBlend, 0.0);
        gl.uniform1f(P.uTaaClamp, 0.0);
        gl.uniform1f(P.uTaaSharp, 0.0);
      }
      gl.drawArrays(gl.TRIANGLES, 0, 3);
      gl.bindFramebuffer(gl.READ_FRAMEBUFFER, histTarget.fbo);
      gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, null);
      gl.blitFramebuffer(0, 0, width, height, 0, 0, width, height, gl.COLOR_BUFFER_BIT, gl.NEAREST);
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
      gl.viewport(0, 0, width, height);
      const swapTarget = histAlt; histAlt = histTarget; histTarget = swapTarget;
      prevCam = [camX, camY, safeAlt];
      prevFwd = [fwd[0], fwd[1], fwd[2]];
      prevRight = [right[0], right[1], right[2]];
      prevUp = [up[0], up[1], up[2]];
      prevFocal = focal;
      histValid = true; histFrames++;
      lastView = overhead ? 'overhead' : 'perspective';
      frames++;
      return true;
    } catch (err) {
      lastError = String(err && err.message || err); available = false; hide();
      console.error('DUSK PATROL WebGL2 render:', lastError);
      return false;
    }
  }
  function stats() {
    return {
      backend: available ? 'webgl2-cdlod' : 'canvas2d-fallback',
      available, frames, width, height, lastError, cameraAlt, view: lastView,
      terrain: 'cdlod-quadtree-mesh', terrainNodes: lastNodeCount, glError: lastGlError,
      treeFade: { near: TREE_FADE_NEAR, far: TREE_FADE_FAR, band: TREE_FADE_BAND, emergeLow: TREE_EMERGE_LOW },
      water: 'shared-intersection-depth-fresnel',
      clouds: 'world-space-lens-clouds',
      trees: 'instanced-cone-mesh+baked-shade', treeTotal: trees.length,
      treeMesh: treeMeshCount[0] + treeMeshCount[1] + treeMeshCount[2], treeBillboards: treeBillCount,
      aa: histFrames > 0 ? 'temporal-reprojection' : 'off', historyFrames: histFrames
    };
  }
  function renderHeightAt(x, y) { return renderHeightSampler ? renderHeightSampler(x, y) : terrainHeightAt(x, y); }
  return { init, resize, hide, render, stats, resetHistory, renderHeightAt };
}
