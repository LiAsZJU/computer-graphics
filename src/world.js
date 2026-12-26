import { TAU, clamp, lerp, smooth, mod, hash2, makeFbm } from './math.js';
import { ENV, PAL, mixc } from './palette.js';

/* ---------------------------------------------------------------- world --- */
const WORLD = 1024;                 // world texture size (power of two)

const TREE_SIDES = 6;           // facets around each cone
const TREE_SHADOW = 1.00;       // shadow length along the ground, per unit of height
/* The three kinds of tree, as the unit tree: height 1, crown radius 1.  A
   trunk [foot, top, radius] and stacked cone tiers [foot, top, radius]; the
   silhouette is this one profile, shared by the WebGL mesh, by its billboards,
   by the baked shade and by the Canvas 2D fallback's sprites. */
const TREE_SHAPES = [
  { trunk: [0.00, 0.20, 0.055], tiers: [[0.10, 0.60, 1.00], [0.44, 0.84, 0.74], [0.68, 1.00, 0.48]] },   // 0 spruce
  { trunk: [0.00, 0.40, 0.070], tiers: [[0.30, 0.78, 1.00], [0.64, 1.00, 0.64]] },                       // 1 pine
  { trunk: null,                  tiers: [[0.00, 0.26, 1.00], [0.18, 0.48, 0.64]] },                       // 2 bush
];
// radius of a tree's silhouette at height v (0..1), as a share of its crown radius
function treeProfileAt(shape, v) {
  let r = 0;
  for (const t of shape.tiers) r = Math.max(r, t[2] * clamp((t[1] - v) / (t[1] - t[0]), 0, 1) * (v >= t[0] ? 1 : 0));
  return r;
}

export { WORLD, TREE_SHAPES, TREE_SHADOW, TREE_SIDES, treeProfileAt };

export function generateWorld() {
  /* Generate the top-down world texture: continuous mountain ranges, carved
     river valleys, dithered biomes, current streaks, banks and vegetation. */
  /* ------------------------------------------------------------ vegetation --- */
  /* One slow noise field decides where the green grows.  Its upper tail is the
     ground the trees stand on, the band just below it the olive scrub around
     them; both thresholds are quantiles of the field, so the woods keep the same
     share of the world whatever the seed.  It is sampled every four units and
     interpolated in between: nothing in it is finer than that. */
  const VEG_N = WORLD / 4;
  const VEG_OFF = [5.47, 4.19];              // where in the noise the world is read
  const VEG_T0 = 0.6304, VEG_T1 = 0.6628;    // scrub from here, woods from here (top 26% / 17%)
  let vegField = null;
  function buildVegField() {
    const vegetation = makeFbm(6, 3, 7717);
    vegField = new Float32Array(VEG_N * VEG_N);
    for (let y = 0; y < VEG_N; y++)
      for (let x = 0; x < VEG_N; x++)
        vegField[y * VEG_N + x] = vegetation(x * 4 / (WORLD / 6) + VEG_OFF[0], y * 4 / (WORLD / 6) + VEG_OFF[1]);
  }
  function vegAt(x, y) {
    const fx = x / 4, fy = y / 4;
    const x0 = Math.floor(fx), y0 = Math.floor(fy);
    const tx = fx - x0, ty = fy - y0;
    const ix = mod(x0, VEG_N), iy = mod(y0, VEG_N);
    const jx = (ix + 1) % VEG_N, jy = (iy + 1) % VEG_N;
    return lerp(lerp(vegField[iy * VEG_N + ix], vegField[iy * VEG_N + jx], tx),
                lerp(vegField[jy * VEG_N + ix], vegField[jy * VEG_N + jx], tx), ty);
  }

  /* The trees are real geometry (see WorldRenderer), so where they stand is
     world data rather than paint.  One candidate per jittered cell: kept where
     the field says woods - thick in the core, thin at the edge - on gentle
     ground above the beach and below the scree, and clear of the tanks.  The
     ground height each tree stands on is filled in by plantTrees() once the
     renderer has its low-passed copy of the terrain, so a tree sits on the
     ground that is actually drawn. */
  let trees = [];                 // x, y, z, kind, height, radius, rotation, tint
  const TREE_GRID = 7.5;
  function placeTrees() {
    const n = Math.round(WORLD / TREE_GRID);
    for (let j = 0; j < n; j++) {
      for (let i = 0; i < n; i++) {
        const x = (i + hash2(i, j, 9001)) * TREE_GRID, y = (j + hash2(i, j, 9002)) * TREE_GRID;
        const f = vegAt(x, y);
        if (f < VEG_T0) continue;
        const h = terrainHeightAt(x, y);
        if (h < 9 || h > 62) continue;                 // above the beach, below the scree
        // the slope over 16 units: the ground as it is drawn, not the height field's jitter
        const dx = terrainHeightAt(x + 8, y) - terrainHeightAt(x - 8, y);
        const dy = terrainHeightAt(x, y + 8) - terrainHeightAt(x, y - 8);
        if (Math.hypot(dx, dy) > 10.9) continue;        // steeper than 0.68: cliffs stay bare
        const r = hash2(i, j, 9003);
        let kind;
        if (f >= VEG_T1) {
          if (r > 0.18 + 0.50 * clamp((f - VEG_T1) / 0.05, 0, 1)) continue;   // thin at the edge, two in three in the core
          kind = hash2(i, j, 9004) < 0.58 ? 0 : 1;     // spruce or pine
        } else {
          if (r > 0.26) continue;
          kind = 2;                                    // a bush out in the scrub
        }
        const a = hash2(i, j, 9005), b = hash2(i, j, 9006);
        let th, tr;
        // no tree stands taller than the 18 units the aircraft keeps above the ground
        if (kind === 0)      { th = 12 + a * 5.5; tr = th * (0.36 + b * 0.08); }
        else if (kind === 1) { th = 11.5 + a * 6; tr = th * (0.44 + b * 0.08); }
        else                 { th = 3.4 + a * 2.4; tr = th * (1.15 + b * 0.35); }
        trees.push({ x, y, z: h, kind, h: th, r: tr, rot: a * TAU, tint: b });
      }
    }
    // nothing stands on a tank
    trees = trees.filter(t => targets.every(g => g.kind !== 'tank' ||
      Math.hypot(mod(t.x - g.x + WORLD / 2, WORLD) - WORLD / 2, mod(t.y - g.y + WORLD / 2, WORLD) - WORLD / 2) > 22));
  }

  /* nudge a target onto suitable terrain (ships on water, tanks on land) */
  function snapToTerrain(x, y, wantWater) {
    for (let r = 0; r < 60; r++) {
      for (let a = 0; a < 20; a++) {
        const ang = a / 20 * TAU;
        const px = Math.round(x + Math.cos(ang) * r * 3.2);
        const py = Math.round(y + Math.sin(ang) * r * 3.2);
        const h = terrainHeightAt(px, py);
        if (wantWater ? h < -8 : h > 16) {
          return [mod(px, WORLD), mod(py, WORLD)];
        }
      }
    }
    return [mod(Math.round(x), WORLD), mod(Math.round(y), WORLD)];
  }

  function mkTarget(x, y, kind, id) {
    return { x, y, kind, id: kind === 'ship' ? 'S-' + (id + 1) : 'T-' + (id + 1),
             alive: true, hp: kind === 'ship' ? 2 : 1, r: kind === 'ship' ? 15 : 10,
             // world height of the target: ships float on the water, tanks sit on the ground
             z: kind === 'ship' ? 0 : terrainHeightAt(x, y) };
  }
  /* Bilinear signed terrain height in the same units as aircraft altitude.
     The GPU samples the same field with texel centres at i + 0.5, so the JS
     sampler has to use the same convention - otherwise collision and picture
     disagree by half a texel. */
  function terrainHeightAt(x, y) {
    const sx = x - 0.5, sy = y - 0.5;
    const x0 = Math.floor(sx), y0 = Math.floor(sy);
    const fx = sx - x0, fy = sy - y0;
    const ix = mod(x0, WORLD), iy = mod(y0, WORLD);
    const jx = (ix + 1) & (WORLD - 1), jy = (iy + 1) & (WORLD - 1);
    const a = terrainHeights[iy * WORLD + ix], b = terrainHeights[iy * WORLD + jx];
    const c = terrainHeights[jy * WORLD + ix], d = terrainHeights[jy * WORLD + jx];
    return lerp(lerp(a, b, fx), lerp(c, d, fx), fy);
  }

  const worldImage = new ImageData(WORLD, WORLD);
  const d = worldImage.data;
  const terrainHeights = new Float32Array(WORLD * WORLD);
  const waterMask = new Uint8Array(WORLD * WORLD);
  const waveMask = new Uint8Array(WORLD * WORLD);
  const shoalMask = new Uint8Array(WORLD * WORLD);
  buildVegField();

  // Terraced land palette, ordered like the reference plate: ochre, amber and
  // rust carry most of the ground, with olive, khaki and umber as accents.
  // The band noise is clustered about its middle, so the middle of this list
  // is what covers most of the world - it has to be the ochres, not the browns.
  const BANDS = [
    PAL.band8, PAL.band7, PAL.band0, PAL.band1,
    PAL.gold,  PAL.band3, PAL.band4, PAL.band6, PAL.band0
  ];
  const NB = BANDS.length;
  const base = makeFbm(2, 3, 1337);
  const fine = makeFbm(8, 3, 5521);
  const massifs = makeFbm(3, 3, 7271);
  const ridges = makeFbm(4, 3, 9341);
  const detail = makeFbm(36, 4, 6217);
  const hills = makeFbm(12, 3, 2881);
  const shoals = makeFbm(14, 3, 8123);
  const warpX = makeFbm(2, 3, 9001);
  const warpY = makeFbm(2, 3, 4242);
  const bands = makeFbm(2, 4, 5555);

  // Each river centre depends on only one axis. Keep double precision at the banks.
  const crossY = new Float64Array(WORLD), tributaryY = new Float64Array(WORLD);
  for (let x = 0; x < WORLD; x++) {
    const u = x / WORLD;
    crossY[x] = 716 + Math.sin(u * TAU * 2 - 0.7) * 76 + Math.sin(u * TAU * 5 + 1.4) * 28;
    tributaryY[x] = 180 + (1 - Math.abs(2 * u - 1)) * 300 + Math.sin(u * TAU * 4) * 45;
  }
  const wrapDist = d => Math.abs(mod(d + WORLD / 2, WORLD) - WORLD / 2);


  for (let py = 0; py < WORLD; py++) {
    const v = py / WORLD;
    const mainX = 512 + Math.sin(v * TAU * 2 + 0.4) * 88 + Math.sin(v * TAU * 5 - 1.1) * 32;
    for (let px = 0; px < WORLD; px++) {
      // ---- continuous continental relief, not an ocean floor ----
      const cBase = base(px / 512, py / 512);
      const cFine = fine(px / 128, py / 128);
      const e = cBase * 0.80 + cFine * 0.20;
      const massifNoise = massifs(px / WORLD * 3 + 5.2, py / WORLD * 3 + 1.3);
      const massif = smooth(clamp((massifNoise - 0.42) / 0.22, 0, 1));
      let mountain = 0;
      if (massif > 0) {
        const ridgeNoise = 1 - Math.abs(2 * ridges(px / WORLD * 4 + cBase * 0.65, py / WORLD * 4 + cBase * 0.65) - 1);
        const ridge = Math.pow(clamp((ridgeNoise - 0.18) / 0.82, 0, 1), 1.2);
        const detailNoise = 1 - Math.abs(2 * detail(px / WORLD * 36 + cFine * 1.7, py / WORLD * 36 - cBase * 1.7) - 1);
        // Fine noise perturbs the silhouette by at most four percent; broad ridgelines,
        // not high-frequency displacement, define the mountain range.
        mountain = massif * (35 + ridge * 210) * (0.96 + detailNoise * 0.08);
      }
      const rolling = (hills(px / WORLD * 12 + 1.9, py / WORLD * 12 + 8.4) - 0.5) * 18;
      const riverDist = Math.min(wrapDist(px - mainX), wrapDist(py - crossY[px]),
                                 wrapDist(py - tributaryY[px]) / 1.12);
      const riverWidth = 2.0 + cFine * 2.4;
      const valleyFloor = -12 + Math.max(0, riverDist - riverWidth) * 0.55;
      const valleyBlend = 1 - smooth(clamp((riverDist - 8) / 90, 0, 1));
      let height = 22 + (e - 0.5) * 36 + mountain + rolling;
      height = lerp(height, Math.min(height, valleyFloor), valleyBlend);

      let col;
      if (height < 0) {
        // ---- river water: depth bands from the same carved geometry ----
        const t = clamp(-height / 28, 0, 1);
        // t is depth: 0 at the bank, 1 in the deep channel
        if (t < 0.035)     col = mixc([0xff, 0xf4, 0xe2], ENV.water.foam,    t / 0.035);
        else if (t < 0.10) col = mixc(ENV.water.foam,    ENV.water.green,   (t - 0.035) / 0.065);
        else if (t < 0.22) col = mixc(ENV.water.green,   ENV.water.shoal,   (t - 0.10) / 0.12);
        else if (t < 0.42) col = mixc(ENV.water.shoal,   ENV.water.shallow, (t - 0.22) / 0.20);
        else if (t < 0.70) col = mixc(ENV.water.shallow, ENV.water.base,    (t - 0.42) / 0.28);
        else               col = mixc(ENV.water.base,    ENV.water.deep,    (t - 0.70) / 0.30);

        // sandbars live in their own world-space field so they never mix
        // with the wave crests; they read as banks and sand islands
        const shoalField = shoals(px / 74 + 11.7, py / 74 + 4.3);
        if (t > 0.03 && t < 0.28 && riverDist > 5) {
          if (shoalField > 0.615) {
            col = mixc([0xd8, 0xc8, 0xa0], [0xc2, 0xb2, 0x92], 0.30);
            shoalMask[py * WORLD + px] = 1;
          } else if (shoalField > 0.545) {
            col = mixc(ENV.water.green, [0xa8, 0xc8, 0xa0], 0.55);
          }
        }

        // Taper each short reflection and stagger the rows across the river.
        const cellY = py >> 3, cellX = px >> 5;
        if (hash2(cellX, cellY, 4242) > 0.48 && !shoalMask[py * WORLD + px]) {
          const cx = 8 + hash2(cellX, cellY, 55) * 16;
          const cy = 1.5 + hash2(cellX, cellY, 91) * 5;
          const dx = (px & 31) - cx;
          const dy = (py & 7) - cy + dx * 0.09;
          if (dx * dx / 45 + dy * dy < 1) {
            col = mixc(col, ENV.water.shoal, 0.30);
            waveMask[py * WORLD + px] = 1;
          }
        }
      } else {
        // ---- land: domain-warped contour bands ----
        const w1 = warpX(px / 512, py / 512);
        const w2 = warpY(px / 512 + 1.7, py / 512 + 0.9);
        const v = bands(px / 512 + w1 * 0.7, py / 512 + w2 * 0.7);
        const b = v * NB;                       // the band noise clusters about its middle
        const bi0 = Math.floor(b);
        const frac = b - bi0;
        col = BANDS[mod(bi0, NB)];
        // Blend only at the contour boundary. The plateaus stay solid.
        if (frac > 0.81) col = mixc(col, BANDS[mod(bi0 + 1, NB)], smooth((frac - 0.81) / 0.19));

        // sandy banks just above the river waterline
        if (height < 7) {
          col = mixc(col, PAL.sand, clamp((7 - height) / 7, 0, 1) * 0.85);
        }
        // small scattered rocks / shrubs — a couple of texels each
        if (hash2(px, py, 313) > 0.9985) {
          col = mixc(col, PAL.band5, 0.85);
        } else if (hash2(px, py, 317) > 0.9990) {
          col = mixc(col, PAL.band1, 0.8);
        }
      }

      const i = (py * WORLD + px);
      terrainHeights[i] = height;
      if (height < 0) waterMask[i] = 1;
      const o = i * 4;
      d[o] = col[0]; d[o + 1] = col[1]; d[o + 2] = col[2]; d[o + 3] = 255;
    }
  }

  // ---- vegetation: olive scrub over the warm ground, and moss in among it
  // where the trees stand.  A second pass: the slope under a texel needs the
  // heights around it, and the first pass only knows the rows above.
  // Vegetation thins out towards the scree and on steep
  // ground, where nothing grows.
  for (let py = 0; py < WORLD; py++) {
    for (let px = 0; px < WORLD; px++) {
      const i = py * WORLD + px, height = terrainHeights[i];
      if (height < 9 || height >= 66) continue;       // above the beach, below the scree
      const f = vegAt(px, py);
      if (f < VEG_T0 - 0.014) continue;
      // slope over +/- 16 units, wrapped so the world's seam stays invisible;
      // the one-texel slope is mostly the height field's own jitter
      const slope = Math.hypot(terrainHeights[mod(py - 8, WORLD) * WORLD + px] - terrainHeights[mod(py + 8, WORLD) * WORLD + px],
                               terrainHeights[py * WORLD + mod(px - 8, WORLD)] - terrainHeights[py * WORLD + mod(px + 8, WORLD)]) / 16;
      const bare = (1 - smooth(clamp((height - 58) / 8, 0, 1))) * (1 - smooth(clamp((slope - 0.60) / 0.20, 0, 1)));
      const woods = clamp((f - VEG_T1) / 0.014, 0, 1) * bare;
      const scrub = clamp((f - VEG_T0) / 0.014, 0, 1) * bare;
      if (woods <= 0 && scrub <= 0) continue;
      // Small, coherent patches instead of isolated one-texel flecks.
      const patch = hash2(px >> 2, py >> 2, 611);
      const shade = patch < 0.4 ? PAL.scrub : patch < 0.72 ? PAL.scrubLit : PAL.scrubDeep;
      const col = mixc(d.subarray(i * 4, i * 4 + 3), shade, scrub * 0.48 + woods * 0.28);
      d[i * 4] = col[0]; d[i * 4 + 1] = col[1]; d[i * 4 + 2] = col[2];
    }
  }
  const worldPixels = new Uint32Array(d.buffer);  // reuse RGBA bytes for Canvas 2D

  // ---- ground targets ----
  const targets = [];
  const ships = [[190, 300], [760, 180], [430, 700], [880, 610], [300, 840]];
  const tanks = [[620, 330], [150, 640], [900, 380], [520, 120]];
  ships.forEach((p, i) => { const q = snapToTerrain(p[0], p[1], true);  targets.push(mkTarget(q[0], q[1], 'ship', i)); });
  tanks.forEach((p, i) => { const q = snapToTerrain(p[0], p[1], false); targets.push(mkTarget(q[0], q[1], 'tank', i)); });
  placeTrees();
  vegField = null;

  return { worldImage, worldPixels, terrainHeights, terrainHeightAt, waterMask, waveMask, shoalMask, targets, trees };
}
