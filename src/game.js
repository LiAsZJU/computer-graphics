import { beginRoll, rollAngle, updateControls } from './flight.js';
import { TAU, DEG, clamp, lerp, mod, hash2, makeFbm, layerShift } from './math.js';
import { ENV, PAL, rgb, mixc } from './palette.js';
import { generateWorld, WORLD, TREE_SHAPES, TREE_SHADOW, treeProfileAt } from './world.js';
import { buildSprites, mkCanvas } from './sprites.js';
import { createRenderer } from './renderer.js';
import { createAudio } from './audio.js';

export const MAX_MISSILES = 4;

export function startGame(canvas, worldCanvas3D, onFlight, onAmmo, signal) {
  const t0 = performance.now();
  const world = generateWorld();
  const { terrainHeightAt, trees, targets, worldPixels, worldImage, waterMask, waveMask, shoalMask } = world;
  const WorldRenderer = createRenderer(worldCanvas3D, world, signal);
  const { sprChase, sprTop } = buildSprites();
  const audio = createAudio();
  let worldCanvas;
  const ctx = canvas.getContext('2d', { alpha: true });
  let W = 0, H = 0;
  let groundBuffer, imgData, imgU32;

  const CAM = { OVERHEAD: 0, CHASE: 1, COCKPIT: 2 };

  const plane = {
    x: 512, y: 512, alt: 220, climbRate: 0,
    hdg: 0.6, pitch: 0, bank: 0,
    roll: -1, rollDir: 1, rollT: 0,
    speed: 165, boost: 0, boostHeld: false,
    missiles: MAX_MISSILES,
    alive: true, hits: 0, kills: 0, flash: 0
  };
  let camMode = CAM.CHASE;
  let missileList = [], smoke = [], explosions = [], trails = [];
  const mouse = { x: 0, y: 0 };
  let keys = {};
  let time = 0, lastT = 0;
  let camShake = 0, hudFlash = 0;
  let frozen = false;      // the regression harness pins the clock and pauses updates

  const CAM_DIST = 250;   // chase camera distance behind the jet
  let MOUNT = 0;          // camera looks this far below the jet's nose (set on resize)
  const CAM_ALT  = 140;   // chase camera height above the map
  const FOCAL    = 0.9;   // focal length as a fraction of canvas width

  function cycleCam() {
    camMode = (camMode + 1) % 3;
    hudFlash = 0.4;
    publishFlight();
  }
  function startRoll() {
    beginRoll(plane, Math.random() < .5 ? -1 : 1);
  }
  function fireMissile() {
    if (plane.missiles <= 0 || !plane.alive) return;
    plane.missiles--;
    const tgt = lockedTarget();
    missileList.push({
      x: plane.x, y: plane.y, z: plane.alt,
      hdg: plane.hdg, spd: plane.speed * 1.55,
      life: 0, target: tgt, alive: true
    });
    audio.launch();
    onAmmo(plane.missiles);
  }

  /* --------------------------------------------------------------- resize --- */
  function resize() {
    const r = canvas.getBoundingClientRect();
    const oldW = W, oldH = H;
    // Keep the projection and input in logical pixels, with two samples per axis.
    W = clamp(Math.round(r.width / 2), 400, 720);
    H = Math.max(2, Math.round(r.height * W / r.width));
    canvas.width = W * 2; canvas.height = H * 2;
    WorldRenderer.resize(W, H);
    mouse.x = oldW ? mouse.x * W / oldW : W / 2;
    mouse.y = oldH ? mouse.y * H / oldH : H / 2;
    // mount the camera so a level jet puts the horizon at 30% of the screen height
    MOUNT = Math.atan((H / 2 - H * 0.30) / (W * FOCAL));
  }
  /* ---------------------------------------------------------- water flow --- */
  /* A slowly varying flow direction per region of the map, so the wave crests
     all travel roughly the same way nearby instead of every dash being random. */
  const FLOW_N = 64;
  const flowCos = new Float32Array(FLOW_N * FLOW_N);
  const flowSin = new Float32Array(FLOW_N * FLOW_N);
  function buildFlowField() {
    const flow = makeFbm(5, 3, 6161);
    for (let y = 0; y < FLOW_N; y++) {
      for (let x = 0; x < FLOW_N; x++) {
        const a = flow(x / FLOW_N * 5.0, y / FLOW_N * 5.0) * Math.PI * 2;
        flowCos[y * FLOW_N + x] = Math.cos(a);
        flowSin[y * FLOW_N + x] = Math.sin(a);
      }
    }
  }

  /* travelling phase tables make the wave crests roll toward the shore */
  let wavePhaseX = new Float32Array(1024), wavePhaseY = new Float32Array(1024);
  function updateWavePhases() {
    for (let i = 0; i < WORLD; i++) {
      wavePhaseX[i] = Math.sin(time * 2.05 - i * 0.055) * 0.5 + 0.5;
      wavePhaseY[i] = Math.sin(time * 1.30 + i * 0.041) * 0.5 + 0.5;
    }
  }

  /* a ground target drawn at unit scale, pointing along +x */
  function paintTarget(ctx, t) {
    if (t.kind === 'ship') {
      ctx.fillStyle = 'rgba(10,20,30,.25)'; ctx.fillRect(-9, -2, 18, 5);
      ctx.fillStyle = rgb(PAL.foam); ctx.fillRect(-9, -3, 18, 6);
      ctx.fillStyle = rgb(PAL.jetLow); ctx.fillRect(-6, -2, 12, 3);
      ctx.fillStyle = rgb(PAL.jetMid); ctx.fillRect(-2, -5, 5, 4);
      ctx.fillStyle = rgb(PAL.nozzleHot); ctx.fillRect(-1, -7, 2, 3);
    } else {
      ctx.fillStyle = 'rgba(10,20,30,.25)'; ctx.fillRect(-5, -2, 10, 5);
      ctx.fillStyle = rgb(PAL.forest); ctx.fillRect(-5, -4, 10, 7);
      ctx.fillStyle = rgb(PAL.jetLow); ctx.fillRect(-3, -3, 6, 4);
      ctx.fillStyle = rgb(PAL.nozzleHot); ctx.fillRect(-1, -6, 2, 3);
    }
  }

  /* Keep the chase boom on the aircraft's side of a ridge. Raising the camera
     by the terrain under its endpoint makes the whole world jump vertically and
     can still leave the jet occluded. One-unit samples also catch narrow crags.
     The crossing is interpolated, so the boom shortens smoothly instead of
     stepping one unit at a time. */
  function chaseCameraDistance(x, y, alt, yaw) {
    const sx = Math.sin(yaw), sy = Math.cos(yaw);
    let prev = terrainHeightAt(x, y) + 4 - alt;
    for (let d = 1; d <= CAM_DIST; d++) {
      const bx = x - sx * d, by = y + sy * d;
      const cur = terrainHeightAt(bx, by) + 4 - alt;
      if (cur > 0) {
        // the boom ends where the ridge crosses the sight line; interpolate
        const t = prev > 0 ? 0 : prev / (prev - cur);
        return (d - 1) + clamp(t, 0, 1);
      }
      prev = cur;
    }
    return CAM_DIST;
  }

  /* ---------------------------------------------------------- mountains --- */
  let mtnFar, mtnNear;
  /* Three ranges of low-poly peaks. Each layer is a strip of triangular
     facets with irregular heights, a snow line that follows the slope, and
     its own distance so the three of them recede properly. */
  let mtnLayers = [];

  function buildMountains() {
    mtnLayers = ENV.mtn.map((cfg, i) => buildRidge(1024, cfg.spriteH, 1301 + i * 977, cfg));
  }

  function buildRidge(w, h, seed, cfg) {
    const c = mkCanvas(w, h);
    const g = c.getContext('2d');
    const img = g.createImageData(w, h);
    const d = img.data;

    // --- height field from ridged noise -------------------------------------
    // A ridged multifractal gives sharp, naturally varied peaks; the second
    // field modulates their height so neighbouring peaks never merge into a
    // flat plateau. Both fields tile over the strip.
    const Hf = new Float32Array(w);
    const variation = makeFbm(4, 4, seed + 77);
    const peaks = makeFbm(4, 3, seed);
    for (let px = 0; px < w; px++) {
      const t = (px / w) * 4;
      const v1 = peaks(t, 0.5);
      const v2 = variation(t, 0.5);
      const ridge = 1 - Math.abs(2 * v1 - 1);            // sharp crests
      Hf[px] = h * 0.88 * ridge * (0.42 + v2 * 0.62);
    }

    const lit  = mixc(cfg.c, [0xf2, 0xec, 0xf4], 0.34);   // sunlit slope
    const mid  = cfg.c;
    const dark = mixc(cfg.c, [0x18, 0x14, 0x22], 0.28);   // shadowed slope
    const haze = ENV.sky.haze;

    for (let px = 0; px < w; px++) {
      const top = Math.max(0, h - Math.round(Hf[px]));
      const colH = Math.max(1, h - top);
      // the face normal points downhill: a slope rising to the right faces left
      const prev = Hf[(px - 1 + w) % w], next = Hf[(px + 1) % w];
      const slope = next - prev;
      // snow line follows the local relief rather than one global height
      const snowTop = Math.round(top + colH * (0.12 + variation(px / w * 8, 0.2) * 0.42));
      for (let y = top; y < h; y++) {
        const o = (y * w + px) * 4;
        const depth = (y - top) / colH;
        const facingLeft = slope + (depth - 0.42) * 0.64 > 0;
        let col;
        if (y < snowTop) {
          col = facingLeft ? cfg.snow : mixc(cfg.snow, [0x9a, 0x90, 0xa8], 0.34);
        } else {
          col = facingLeft ? lit : mid;
          if (!facingLeft && depth > 0.40) col = dark;
        }
        // atmospheric haze toward the base of the range
        col = mixc(col, haze, cfg.haze * (0.30 + depth * 0.70));
        d[o] = col[0]; d[o + 1] = col[1]; d[o + 2] = col[2]; d[o + 3] = 255;
      }
    }
    g.putImageData(img, 0, 0);
    return c;
  }

  /* ------------------------------------------------------------ clouds --- */
  let cloudSprites = [], cloudPuffs = [], clouds = [];

  /* flat lenticular cloud: a smooth height profile with a slightly wavy top */
  function makeCloud(w, h, bumps, seed) {
    const profile = makeFbm(Math.max(2, Math.round(bumps * 2)), 3, seed);
    const c = mkCanvas(w, h);
    const g = c.getContext('2d');
    const img = g.createImageData(w, h);
    const d = img.data;
    const prof = [];
    for (let x = 0; x < w; x++) {
      const t = x / (w - 1);
      const env = Math.sqrt(Math.max(0, 1 - Math.pow(2 * t - 1, 2)));  // rounded caps
      const n = profile(t * bumps * 2.0, 0.5);
      const half = h * 0.5 * env * (0.70 + n * 0.62);
      prof.push(half);
    }
    for (let x = 0; x < w; x++) {
      const half = prof[x];
      if (half < 0.6) continue;
      const mid = h * 0.52;
      const top = Math.round(mid - half);
      const bot = Math.round(mid + half * 0.62);                 // flatter underside
      for (let y = Math.max(0, top); y <= Math.min(h - 1, bot); y++) {
        const o = (y * w + x) * 4;
        const edge = Math.min(y - top, bot - y);
        const shade = clamp(1 - edge / 2.2, 0, 1) * 0.40;
        const col = mixc(PAL.cloud, PAL.cloudShade, shade);
        d[o] = col[0]; d[o + 1] = col[1]; d[o + 2] = col[2]; d[o + 3] = 255;
      }
    }
    g.putImageData(img, 0, 0);
    return c;
  }

  /* top-down puff: a lumpy blob of overlapping circles */
  function makeCloudPuff(w, h, bumps, seed) {
    const c = mkCanvas(w, h);
    const g = c.getContext('2d');
    const img = g.createImageData(w, h);
    const d = img.data;
    const circles = [];
    for (let i = 0; i < bumps; i++) {
      const t = (i + 0.5) / bumps;
      const r = h * (0.30 + hash2(i, seed, 3) * 0.26);
      const x = Math.max(r + 1, Math.min(w - r - 2, 8 + t * (w - 16)));
      const y = clamp(h / 2 + (hash2(i, seed, 7) - 0.5) * h * 0.35, r + 1, h - r - 1);
      circles.push({ x, y, r });
    }
    for (let y = 0; y < h; y++) {
      for (let x = 0; x < w; x++) {
        let inside = false;
        for (const q of circles) {
          const dx = x - q.x, dy = y - q.y;
          if (dx * dx + dy * dy <= q.r * q.r) { inside = true; break; }
        }
        if (!inside) continue;
        const o = (y * w + x) * 4;
        const shade = clamp((y / h - 0.45) * 1.5, 0, 1) * 0.55;
        const col = mixc(PAL.cloud, PAL.cloudShade, shade);
        d[o] = col[0]; d[o + 1] = col[1]; d[o + 2] = col[2]; d[o + 3] = 255;
      }
    }
    g.putImageData(img, 0, 0);
    return c;
  }

  function buildClouds() {
    cloudSprites = [
      makeCloud(116, 22, 6, 11),
      makeCloud(80, 15, 5, 27),
      makeCloud(56, 11, 4, 43),
      makeCloud(146, 18, 7, 61)
    ];
    cloudPuffs = [
      makeCloudPuff(120, 46, 6, 11),
      makeCloudPuff(86, 34, 5, 27),
      makeCloudPuff(58, 24, 4, 43),
      makeCloudPuff(146, 52, 7, 61)
    ];
    clouds = [];
    for (let i = 0; i < 16; i++) {
      const gx = i % 4, gy = (i / 4) | 0;
      const cx0 = (gx + 0.12 + hash2(gx, gy, 17) * 0.76) * (WORLD / 4);
      const cy0 = (gy + 0.12 + hash2(gx, gy, 29) * 0.76) * (WORLD / 4);
      clouds.push({
        x: cx0, y: cy0, x0: cx0, y0: cy0,
        z: 48 + hash2(gx, gy, 31) * 92,   // low, just above the ground
        v: i % cloudSprites.length,
        s: 0.62 + hash2(gx, gy, 37) * 0.55
      });
    }
  }

  /* clouds as billboards in the 3D cameras */
  function drawCloudsChase(camX, camY, camZ, yaw, pitch, focal, horizonY) {
    for (const cl of clouds) {
      const p = worldToScreen(cl.x, cl.y, cl.z, camX, camY, camZ, yaw, pitch, focal, horizonY);
      if (!p || p.x < -260 || p.x > W + 260 || p.y < -180 || p.y > H + 180) continue;
      if (p.d < 170) continue;                       // too close to read as a cloud
      const sp = cloudSprites[cl.v];
      const sc = (focal / p.d) * cl.s;
      const w = sp.width * sc, h = sp.height * sc;
      if (w < 1 || h < 1) continue;
      ctx.globalAlpha = clamp((p.d - 170) / 220, 0, 1);
      ctx.drawImage(sp, p.x - w / 2, p.y - h, w, h);
      ctx.globalAlpha = 1;
    }
  }

  /* clouds seen from straight above: the sprite squashed into a top-down puff */
  function drawCloudsOverhead() {
    for (const cl of clouds) {
      const sp = cloudSprites[cl.v];
      const sx = mod(cl.x - plane.x + W / 2, WORLD);
      const sy = mod(cl.y - plane.y + H / 2, WORLD);
      if (sx > W + 140 || sy > H + 140) continue;
      const pf = cloudPuffs[cl.v];
      const w = pf.width * cl.s, h = pf.height * cl.s;
      ctx.save();
      ctx.globalAlpha = 0.92;
      ctx.drawImage(pf, sx - w / 2, sy - h / 2, w, h);
      ctx.restore();
    }
  }

  /* --------------------------------------------------------- ground render --- */
  /* Perspective ground plane, inverse-mapped per pixel (Mode-7 style). */
  const FAR = 4200;

  function renderGround(camX, camY, yaw, horizonRow, focal, camAlt, pitch) {
    if (!imgData || imgData.width !== W || imgData.height !== H) {
      groundBuffer = mkCanvas(W, H);
      imgData = ctx.createImageData(W, H);
      imgU32 = new Uint32Array(imgData.data.buffer);
    }
    updateWavePhases();
    const fx = Math.sin(yaw), fy = -Math.cos(yaw);   // forward
    const rx = Math.cos(yaw), ry = Math.sin(yaw);    // right
    const wTex = WORLD;
    // the water mirrors the sky, so the haze that swallows it is the sky's
    // horizon colour rather than a neutral grey
    const skyRef = mixc(ENV.sky.haze, ENV.sky.low, 0.30);
    const fr = skyRef[0], fg = skyRef[1], fb = skyRef[2];
    const cp = Math.cos(pitch), sp = Math.sin(pitch);

    const start = Math.max(0, horizonRow + 1);
    for (let y = start; y < H; y++) {
      const ndcY = (H / 2 - y) / focal;
      const denom = sp - cp * ndcY;
      if (denom <= 0.0001) continue;
      const t = Math.min(FAR, camAlt / denom);
      // distance haze — hides the ultra-stretched texture rows near the horizon
      const fog = clamp((t - 420) / 3000, 0, 1) * 0.74;
      const k = cp + sp * ndcY;
      let wx = camX + fx * k * t;
      let wy = camY + fy * k * t;
      const stepX = rx * t / focal, stepY = ry * t / focal;
      let o = y * W;
      for (let x = 0; x < W; x++, o++) {
        const tx = (wx | 0) & (wTex - 1);
        const ty = (wy | 0) & (wTex - 1);
        const idx = ty * wTex + tx;
        if (fog <= 0.003 && !waterMask[idx]) {
          imgU32[o] = worldPixels[idx];
        } else {
          const p = worldPixels[idx];
          let r = p & 255, g = (p >> 8) & 255, b = (p >> 16) & 255;
          if (waterMask[idx]) {
            if (waveMask[idx]) {
              // crests travel along the local flow direction
              const cell = ((ty >> 6) & 63) * FLOW_N + ((tx >> 6) & 63);
              const cf = flowCos[cell], sf = flowSin[cell];
              const phase = time * 2.05 - (tx * cf + ty * sf) * 0.055;
              const sh = Math.sin(phase) * 0.5 + 0.5;
              const m = 0.14 + 0.48 * sh;                   // crests brighten as they roll
              r += (226 - r) * m; g += (238 - g) * m; b += (236 - b) * m;
            } else {
              // gentle surface shimmer, no trig in the hot path
              const sh = wavePhaseX[tx] * 0.7 + wavePhaseY[ty] * 0.3;
              const m = 0.11 * sh;
              r += (196 - r) * m; g += (219 - g) * m; b += (234 - b) * m;
            }
          }
          if (fog > 0.003) { r += (fr - r) * fog; g += (fg - g) * fog; b += (fb - b) * fog; }
          imgU32[o] = 0xff000000 |
            (((b + 0.5) | 0) << 16) | (((g + 0.5) | 0) << 8) | ((r + 0.5) | 0);
        }
        wx += stepX; wy += stepY;
      }
    }
    if (start < H) {
      groundBuffer.getContext('2d').putImageData(imgData, 0, 0, 0, start, W, H - start);
      ctx.drawImage(groundBuffer, 0, start, W, H - start, 0, start, W, H - start);
    }
  }

  /* ------------------------------------------------------------ overhead --- */
  function renderOverhead() {
    if (!worldCanvas) {
      worldCanvas = mkCanvas(WORLD, WORLD);
      worldCanvas.getContext('2d').putImageData(worldImage, 0, 0);
    }
    const ox = Math.round(plane.x - W / 2);
    const oy = Math.round(plane.y - H / 2);
    const wTex = WORLD;
    // draw in 4 quadrants so we can wrap
    const x0 = mod(ox, wTex), y0 = mod(oy, wTex);
    const x1 = Math.min(W, wTex - x0), y1 = Math.min(H, wTex - y0);
    ctx.drawImage(worldCanvas, x0, y0, x1, y1, 0, 0, x1, y1);
    if (x1 < W) ctx.drawImage(worldCanvas, 0, y0, W - x1, y1, x1, 0, W - x1, y1);
    if (y1 < H) {
      ctx.drawImage(worldCanvas, x0, 0, x1, H - y1, 0, y1, x1, H - y1);
      if (x1 < W) ctx.drawImage(worldCanvas, 0, 0, W - x1, H - y1, x1, y1, W - x1, H - y1);
    }
  }

  /* ------------------------------------------------------- trees, Canvas 2D --- */
  /* The Canvas 2D fallback has no geometry to draw, so its trees are pixel
     sprites with the same silhouettes as the mesh, lit from the sun's side and
     planted in the same places: upright and sorted far to near in the
     first-person views, as crowns over their shade on the tactical map. */
  let treeSprites = null;
  function buildTreeSprites() {
    treeSprites = TREE_SHAPES.map((sh, kind) => [false, true].map(litRight => {
      const w = kind === 2 ? 13 : 11, h = kind === 2 ? 7 : 15;
      const c = mkCanvas(w, h), g = c.getContext('2d');
      const img = g.createImageData(w, h), d = img.data;
      for (let y = 0; y < h; y++) {
        const v = 1 - y / (h - 1);                           // height up the tree, 0 at the foot
        for (let x = 0; x < w; x++) {
          const u = (x + 0.5) / w * 2 - 1;                   // -1..1 across the crown
          const o = (y * w + x) * 4;
          let col = null;
          if (Math.abs(u) <= treeProfileAt(sh, v)) {
            const lit = litRight ? u > -0.15 : u < 0.15;
            col = kind === 2 ? (lit ? PAL.scrub : [0x3a, 0x46, 0x22]) : (lit ? PAL.forestLit : PAL.forest);
          } else if (sh.trunk && Math.abs(u) <= 0.13 && v <= sh.trunk[1]) {
            col = PAL.band6;
          }
          if (!col) continue;
          d[o] = col[0]; d[o + 1] = col[1]; d[o + 2] = col[2]; d[o + 3] = 255;
        }
      }
      g.putImageData(img, 0, 0);
      return c;
    }));
  }
  function drawTreesChase(camX, camY, camZ, yaw, focal, horizonY) {
    if (!treeSprites || !trees.length) return;
    const sunRight = Math.sin(ENV.sky.sunAz - yaw) > 0;      // is the sun on the right of the view?
    const near = [];
    for (let ty = -1; ty <= 1; ty++) {
      for (let tx = -1; tx <= 1; tx++) {
        for (const t of trees) {
          const wx = t.x + tx * WORLD, wy = t.y + ty * WORLD;
          const dx = wx - camX, dy = wy - camY;
          if (dx * dx + dy * dy > 3200 * 3200) continue;      // under two pixels tall beyond this
          const p = worldToScreen(wx, wy, 0, camX, camY, camZ, yaw, 0, focal, horizonY);
          if (!p || p.x < -60 || p.x > W + 60 || p.y < -60 || p.y > H + 60) continue;
          near.push({ t, x: p.x, y: p.y, d: p.d });
        }
      }
    }
    near.sort((a, b) => b.d - a.d);                          // far ones first: the near ones stand in front
    ctx.imageSmoothingEnabled = true;
    for (const e of near) {
      const k = focal / e.d, w = Math.max(1, Math.round(e.t.r * 2 * k)), h = Math.max(1, Math.round(e.t.h * k));
      ctx.drawImage(treeSprites[e.t.kind][sunRight ? 1 : 0], Math.round(e.x - w / 2), Math.round(e.y - h), w, h);
    }
  }
  // a crisp pixel disc, row by row
  function treeDisc(cx, cy, r, col) {
    ctx.fillStyle = rgb(col);
    for (let y = Math.round(cy - r); y <= Math.round(cy + r); y++) {
      const dy = (y + 0.5 - cy) / r;
      if (dy < -1 || dy > 1) continue;
      const hw = Math.round(r * Math.sqrt(1 - dy * dy));
      ctx.fillRect(Math.round(cx - hw), y, hw * 2 + 1, 1);
    }
  }
  function drawTreesOverhead() {
    if (!trees.length) return;
    const ox = plane.x - W / 2, oy = plane.y - H / 2;
    const sunX = Math.sin(ENV.sky.sunAz), sunY = -Math.cos(ENV.sky.sunAz);   // horizontal, towards the sun
    const list = [];
    for (let ty = -1; ty <= 1; ty++) {
      for (let tx = -1; tx <= 1; tx++) {
        for (const t of trees) {
          const x = t.x + tx * WORLD - ox, y = t.y + ty * WORLD - oy;
          if (x < -40 || x > W + 40 || y < -40 || y > H + 40) continue;
          list.push({ t, x, y });
        }
      }
    }
    // the shade each one throws, away from the sun, then the crowns over it
    ctx.fillStyle = 'rgba(24,22,12,.32)';
    for (const e of list) {
      const len = e.t.h * TREE_SHADOW;
      ctx.beginPath();
      ctx.ellipse(e.x - sunX * len * 0.5, e.y - sunY * len * 0.5, len * 0.5 + e.t.r * 0.7, e.t.r * 0.8,
                  Math.atan2(-sunY, -sunX), 0, TAU);
      ctx.fill();
    }
    for (const e of list) {
      const bush = e.t.kind === 2, r = e.t.r;
      treeDisc(e.x + sunX * r * 0.45, e.y + sunY * r * 0.45, r, bush ? PAL.scrub : PAL.forestLit);
      treeDisc(e.x - sunX * r * 0.25, e.y - sunY * r * 0.25, r * 0.86, bush ? [0x3a, 0x46, 0x22] : PAL.forest);
    }
  }

  /* --------------------------------------------------------------- sky ---- */
  function renderSky(horizonY) {
    const S = ENV.sky;
    const gradient = ctx.createLinearGradient(0, horizonY - W * 0.60, 0, horizonY);
    gradient.addColorStop(0, rgb(S.top));
    gradient.addColorStop(0.64, rgb(S.mid));
    gradient.addColorStop(1, rgb(S.low));
    ctx.fillStyle = gradient;
    ctx.fillRect(0, 0, W, H);

    // soft sunset glow where the sun sits (its azimuth is fixed in world space)
    const sun = sunScreenPos(horizonY);
    if (sun) {
      const r = Math.max(40, W * 0.26);
      const breathe = 0.92 + 0.08 * Math.sin(time * 0.6);
      const g = ctx.createRadialGradient(sun.x, sun.y, 0, sun.x, sun.y, r);
      g.addColorStop(0, 'rgba(246,200,146,' + (0.55 * breathe).toFixed(3) + ')');
      g.addColorStop(0.35, 'rgba(240,175,140,' + (0.22 * breathe).toFixed(3) + ')');
      g.addColorStop(1, 'rgba(240,175,140,0)');
      ctx.fillStyle = g;
      ctx.fillRect(sun.x - r, sun.y - r, r * 2, r * 2);
    }

    // pink atmospheric haze where the sky meets the far range
    const hb = ctx.createLinearGradient(0, horizonY - 46, 0, horizonY + 3);
    hb.addColorStop(0, 'rgba(216,182,180,0)');
    hb.addColorStop(1, 'rgba(216,182,180,.55)');
    ctx.fillStyle = hb;
    ctx.fillRect(0, horizonY - 46, W, 50);
  }

  /* where the sun projects on screen, given the camera heading */
  function sunScreenPos(horizonY) {
    const rel = wrapAngle(ENV.sky.sunAz - plane.hdg);
    if (Math.abs(rel) > 1.25) return null;               // behind the camera
    const focal = W * FOCAL;
    const x = W / 2 + Math.tan(rel) * focal;
    const y = horizonY - Math.tan(ENV.sky.sunAlt) * focal;
    if (x < -W * 0.4 || x > W * 1.4) return null;
    return { x, y };
  }
  function wrapAngle(a) { return ((a + Math.PI) % TAU + TAU) % TAU - Math.PI; }

  /* soft haze where the ground meets the horizon, so the join is not a hard line */
  function renderHorizonHaze(horizonY) {
    const g = ctx.createLinearGradient(0, horizonY - 4, 0, horizonY + 26);
    g.addColorStop(0, 'rgba(206,178,188,.85)');
    g.addColorStop(0.45, 'rgba(206,178,188,.28)');
    g.addColorStop(1, 'rgba(206,178,188,0)');
    ctx.fillStyle = g;
    ctx.fillRect(0, horizonY - 4, W, 30);
  }

  /* ---------------------------------------------------------- mountains ---- */
  /* draw the three ranges back to front, each with its own parallax and scale */
  function renderMountains(horizonY, camX, camY, yaw, focal, camAlt) {
    for (let i = 0; i < mtnLayers.length; i++) {
      const cfg = ENV.mtn[i];
      const layer = mtnLayers[i];
      const shift = layerShift(cfg.az, cfg.dist, camX, camY, yaw, focal);
      // the base of a range stands on the ground at its distance, so nearer
      // ranges sit lower on screen and read bigger
      const baseY = horizonY + (camAlt / cfg.dist) * focal;
      const drawH = cfg.h;
      const drawW = cfg.w;
      const y = Math.round(baseY - drawH);
      ctx.globalAlpha = 1;
      // tile the range so it always reaches past both edges of the frame
      const k0 = Math.floor((0 - shift) / drawW), k1 = Math.ceil((W - shift) / drawW);
      for (let k = k0; k <= k1; k++) {
        ctx.drawImage(layer, Math.round(shift + k * drawW), y, drawW, drawH);
      }
      // mist pooling in the valley in front of this range (one seamless band)
      const mTop = Math.round(baseY - drawH * 0.55);
      const mg = ctx.createLinearGradient(0, mTop, 0, Math.round(baseY + 3));
      mg.addColorStop(0, 'rgba(216,182,180,0)');
      mg.addColorStop(1, 'rgba(216,182,180,' + (0.24 * (1 - i * 0.30)).toFixed(2) + ')');
      ctx.fillStyle = mg;
      ctx.fillRect(0, mTop, W, Math.round(baseY + 3) - mTop);
    }
  }

  /* ------------------------------------------------------------ entities --- */
  function drawTopJet() {
    const rolling = plane.roll >= 0;
    const rollAng = rollAngle(plane);
    ctx.save();
    ctx.translate(Math.round(W / 2), Math.round(H / 2));
    ctx.rotate(plane.hdg);
    const s = 0.66;
    // Seen from above, a barrel roll turns the jet about its own fore-and-aft
    // axis: the heading does not move, the wings just foreshorten as they go
    // edge-on and come back.  Spinning the whole sprite would read as the jet
    // pirouetting on the spot, which is a different manoeuvre.
    ctx.scale(s * (rolling ? Math.abs(Math.cos(rollAng)) : 1), s);
    const sun = ENV.sky.sunAz - plane.hdg;
    ctx.drawImage(sprTop(Math.sin(sun), Math.cos(sun)), -45, -92, 91, 92);
    if (plane.boost > 0.04) {
      const len = 8 + plane.boost * 26;
      const w0 = 3.0 + plane.boost * 3.0;
      drawBurner(-6, 0, len, w0, 1.2);
      drawBurner(6, 0, len, w0, 3.1);
    }
    ctx.restore();
  }
  function drawChaseJet() {
    const cx = Math.round(W / 2), cy = Math.round(H * 0.68);
    const bank = plane.bank;
    const rolling = plane.roll >= 0;
    const rollAng = rollAngle(plane);
    ctx.save();
    ctx.translate(cx, cy);
    // The bank tilts the jet; a barrel roll turns it about its own longitudinal
    // axis, which from behind is a turn in the picture plane: the wings sweep up
    // and over, the jet shows its belly at half a roll, and the wings come back
    // the way they started.
    ctx.rotate(bank * 0.34);
    ctx.scale(1 - Math.abs(bank) * 0.10, 1);
    const s = 0.96;
    ctx.scale(s, s);
    // the roll turns about the sprite's own centre, so it is around the jet's
    // axis; the sprite itself stays exactly where it was drawn before
    ctx.translate(0.5, -34);
    ctx.rotate(rollAng);
    if (rolling && Math.cos(rollAng) < 0) ctx.scale(1, -1);   // belly towards the eye
    const sun = ENV.sky.sunAz - plane.hdg;
    const tilt = bank * 0.34 + rollAng;
    const side = Math.sin(sun) * Math.cos(tilt) - Math.sin(ENV.sky.sunAlt) * Math.sin(tilt);
    ctx.drawImage(sprChase(side, Math.cos(sun)), -88.5, -34, 177, 68);
    // afterburner cones (drawn in front of the nozzles, toward the camera); they
    // swing round with the jet, the way the exhaust does
    if (plane.boost > 0.04) {
      const len = 7 + plane.boost * 28;
      const w0 = 3.2 + plane.boost * 3.6;
      drawBurner(-11.5, 34, len, w0, 0.0);
      drawBurner(10.5, 34, len, w0, 2.4);
    }
    ctx.restore();
  }
  /* a long tapering afterburner: orange body narrowing to a pale yellow tip */
  function drawBurner(cx, y0, len, w0, seed) {
    const n = Math.max(10, Math.round(len));
    for (let i = 0; i < n; i++) {
      const t = i / n;
      const wob = 1 + Math.sin(t * 8.5 + time * 12 + seed) * 0.11;
      const w = w0 * Math.pow(1 - t, 0.60) * wob;
      if (w < 0.6) break;
      const col = t < 0.30 ? PAL.flameOut : t < 0.70 ? PAL.flameMid : PAL.flameIn;
      ctx.fillStyle = rgb(col);
      const ww = Math.max(1, Math.round(w));
      ctx.fillRect(Math.round(cx - ww / 2), Math.round(y0 + len * t), ww, 1);
    }
  }

  /* contrail: history of wingtip positions */
  function pushTrail() {
    const rx = Math.cos(plane.hdg), ry = Math.sin(plane.hdg);
    const off = 27.5;
    // Bank rotates the entire chase boom offset, roll only the sprite.
    const bank = plane.bank * 0.34, roll = rollAngle(plane);
    const cb = Math.cos(bank), sb = Math.sin(bank);
    const cr = Math.cos(roll), sr = Math.sin(roll);
    const scaleX = 1 - Math.abs(plane.bank) * 0.10;
    const tipY = cr < 0 ? -7.68 : 7.68;
    const centerX = -sr * tipY * scaleX;
    const centerY = cr * tipY - 34 * 0.96;
    trails.push({
      x1: plane.x + rx * off + ry * 17, y1: plane.y + ry * off - rx * 17,
      x2: plane.x - rx * off + ry * 17, y2: plane.y - ry * off - rx * 17,
      x: plane.x, y: plane.y, time,
      rootX: cb * centerX - sb * centerY,
      rootY: sb * centerX + cb * centerY,
      tipX: 81 * (cb * cr * scaleX - sb * sr),
      tipY: 81 * (sb * cr * scaleX + cb * sr)
    });
    if (trails.length > 90) trails.shift();
  }
  function drawTrails() {
    ctx.save();
    ctx.globalAlpha = 0.5;
    for (let i = 0; i < trails.length - 1; i++) {
      const a = trails[i], b = trails[i + 1];
      const al = (i / trails.length) * 0.55;
      ctx.strokeStyle = `rgba(236,244,252,${al.toFixed(3)})`;
      ctx.lineWidth = 1;
      ctx.setLineDash([3, 4]);
      const ax1 = mod(a.x1 - plane.x + W / 2, WORLD), ay1 = mod(a.y1 - plane.y + H / 2, WORLD);
      const ax2 = mod(a.x2 - plane.x + W / 2, WORLD), ay2 = mod(a.y2 - plane.y + H / 2, WORLD);
      const bx1 = mod(b.x1 - plane.x + W / 2, WORLD), by1 = mod(b.y1 - plane.y + H / 2, WORLD);
      const bx2 = mod(b.x2 - plane.x + W / 2, WORLD), by2 = mod(b.y2 - plane.y + H / 2, WORLD);
      // skip segments that straddle the world wrap
      if (Math.abs(ax1 - bx1) < W * 0.5 && Math.abs(ay1 - by1) < H * 0.5 &&
          Math.hypot(bx1 - ax1, by1 - ay1) < 70) {
        ctx.beginPath(); ctx.moveTo(ax1, ay1); ctx.lineTo(bx1, by1); ctx.stroke();
      }
      if (Math.abs(ax2 - bx2) < W * 0.5 && Math.abs(ay2 - by2) < H * 0.5 &&
          Math.hypot(bx2 - ax2, by2 - ay2) < 70) {
        ctx.beginPath(); ctx.moveTo(ax2, ay2); ctx.lineTo(bx2, by2); ctx.stroke();
      }
    }
    ctx.setLineDash([]);
    ctx.restore();
  }

  /* ----------------------------------------------------------- targeting --- */
  function lockedTarget() {
    let best = null, bestScore = -1;
    const fx = Math.sin(plane.hdg), fy = -Math.cos(plane.hdg);
    for (const t of targets) {
      if (!t.alive) continue;
      const dx = t.x - plane.x, dy = t.y - plane.y;
      const dist = Math.hypot(dx, dy);
      if (dist > 1400) continue;
      const dot = (dx * fx + dy * fy) / (dist || 1);
      if (dot < 0.86) continue;                 // ~30° cone
      const score = dot * 100 - dist / 40;
      if (score > bestScore) { bestScore = score; best = t; }
    }
    return best;
  }

  /* project a world point to screen for the current camera (cockpit/chase) */
  function worldToScreen(wx, wy, wz, camX, camY, camZ, yaw, pitch, focal, horizonY, roll = 0) {
    const dx = wx - camX, dy = wy - camY, dz = wz - camZ;
    const fx = Math.sin(yaw) * Math.cos(pitch), fy = -Math.cos(yaw) * Math.cos(pitch), fz = -Math.sin(pitch);
    const rx0 = Math.cos(yaw), ry0 = Math.sin(yaw), rz0 = 0;
    const ux0 = Math.sin(yaw) * Math.sin(pitch), uy0 = -Math.cos(yaw) * Math.sin(pitch), uz0 = Math.cos(pitch);
    // a barrel roll turns the camera with the jet, so the whole world turns
    const cr = Math.cos(roll), sr = Math.sin(roll);
    const rx = rx0 * cr + ux0 * sr, ry = ry0 * cr + uy0 * sr, rz = rz0 * cr + uz0 * sr;
    const ux = ux0 * cr - rx0 * sr, uy = uy0 * cr - ry0 * sr, uz = uz0 * cr - rz0 * sr;
    const zc = dx * fx + dy * fy + dz * fz;
    if (zc <= 0.001) return null;
    const xc = dx * rx + dy * ry + dz * rz;
    const yc = dx * ux + dy * uy + dz * uz;
    return {
      x: W / 2 + (xc / zc) * focal,
      y: horizonY - (yc / zc) * focal,
      d: zc
    };
  }

  /* --------------------------------------------------------------- HUD ----- */
  function drawHudGreen(camX, camY, camZ, yaw, pitch, focal, horizonY, showTargets, camPitch, roll = 0) {
    const G = PAL.hudGreen;
    ctx.save();
    ctx.strokeStyle = `rgb(${G[0]},${G[1]},${G[2]})`;
    ctx.fillStyle   = `rgb(${G[0]},${G[1]},${G[2]})`;
    ctx.lineWidth = 1;
    // drop shadow keeps the symbology legible over bright terrain
    ctx.shadowColor = 'rgba(0,0,0,.55)';
    ctx.shadowOffsetX = 1; ctx.shadowOffsetY = 1;
    ctx.font = '7px Consolas, monospace';
    ctx.textAlign = 'center';

    const LAD = focal * 0.22;            // pitch-ladder scale
    const tanCam = Math.tan(camPitch || 0);
    const ladder = [-20, -10, -5, 0, 5, 10, 20];

    // ---- pitch ladder (world-referenced, compressed toward the horizon) ----
    // A barrel roll carries the ladder with it: the ladder belongs to the world,
    // and in the cockpit the world turns with the pilot.
    if (roll) {
      ctx.save();
      ctx.translate(W / 2, H / 2);
      ctx.rotate(roll);
      ctx.translate(-W / 2, -H / 2);
    }
    for (const p of ladder) {
      const y = horizonY + LAD * (Math.tan(p * Math.PI / 180 + tanCam) - tanCam);
      if (y < -30 || y > H) continue;
      // Every rung is the same length, so the numerals line up in a column
      // instead of stepping sideways as the angle grows.
      const half = 30;
      if (p === 0) {
        ctx.globalAlpha = 0.95;
        ctx.beginPath();
        ctx.moveTo(W / 2 - half - 14, y); ctx.lineTo(W / 2 - 24, y);
        ctx.moveTo(W / 2 + 24, y); ctx.lineTo(W / 2 + half + 14, y);
        ctx.stroke();
        ctx.strokeRect(W / 2 - 7, y - 5, 14, 10);
        ctx.beginPath(); ctx.moveTo(W / 2, y - 9); ctx.lineTo(W / 2, y - 5); ctx.stroke();
      } else {
        ctx.globalAlpha = 0.72;
        ctx.beginPath();
        ctx.moveTo(W / 2 - half, y); ctx.lineTo(W / 2 - 12, y);
        ctx.moveTo(W / 2 + 12, y); ctx.lineTo(W / 2 + half, y);
        ctx.stroke();
        const rr = p < 0 ? -4 : 4;
        ctx.beginPath();
        ctx.moveTo(W / 2 - half, y); ctx.lineTo(W / 2 - half, y + rr);
        ctx.moveTo(W / 2 + half, y); ctx.lineTo(W / 2 + half, y + rr);
        ctx.stroke();
        ctx.globalAlpha = 0.88;
        ctx.fillText(String(Math.abs(p)), W / 2 - half - 9, y + 3);
        ctx.fillText(String(Math.abs(p)), W / 2 + half + 9, y + 3);
      }
    }
    if (roll) ctx.restore();
    ctx.globalAlpha = 1;

    // ---- altitude tape (top centre, thousands of feet) ----
    const altK = plane.altFt / 1000;
    const tapeY = 22;
    const tapeX = W / 2;
    ctx.globalAlpha = 0.9;
    ctx.beginPath(); ctx.moveTo(tapeX - 72, tapeY); ctx.lineTo(tapeX + 72, tapeY); ctx.stroke();
    for (let k = Math.floor(altK) - 2; k <= Math.ceil(altK) + 2; k++) {
      const x = tapeX + (k - altK) * 34;
      if (x < tapeX - 74 || x > tapeX + 74) continue;
      ctx.beginPath(); ctx.moveTo(x, tapeY); ctx.lineTo(x, tapeY + 5); ctx.stroke();
      ctx.fillText(String(k), x, tapeY - 4);
    }
    ctx.globalAlpha = 1;
    ctx.beginPath();
    ctx.moveTo(tapeX - 5, tapeY + 6); ctx.lineTo(tapeX + 5, tapeY + 6); ctx.lineTo(tapeX, tapeY + 12);
    ctx.closePath(); ctx.fill();

    // ---- target tracks ----
    if (showTargets) {
      for (const t of targets) {
        if (!t.alive) continue;
        const track3D = WorldRenderer.stats().available;
        const trackPitch = track3D ? camPitch : pitch;
        const trackHorizon = track3D ? H / 2 : horizonY;
        const p = worldToScreen(t.x, t.y, t.z, camX, camY, camZ, yaw, trackPitch, focal, trackHorizon, roll);
        if (!p) continue;
        if (p.x < -80 || p.x > W + 80 || p.y < -60 || p.y > H + 60) continue;
        const dist = Math.hypot(t.x - plane.x, t.y - plane.y);
        ctx.globalAlpha = 0.5;
        ctx.setLineDash([4, 4]);
        ctx.beginPath(); ctx.moveTo(W / 2, horizonY); ctx.lineTo(p.x, p.y); ctx.stroke();
        ctx.setLineDash([]);
        ctx.globalAlpha = 0.95;
        const bw = 22, bh = 13;
        ctx.strokeRect(p.x - bw / 2, p.y - bh / 2, bw, bh);
        ctx.fillText(t.id, p.x + bw / 2 + 5, p.y - 2);
        ctx.fillText(Math.round(dist) + '', p.x + bw / 2 + 5, p.y + 8);
      }
    }
    ctx.restore();
  }

  /* --------------------------------------------------- instrument panel ---- */
  /* The instrument panel is almost entirely static, so the glare shield, the
     gauge faces and the labels are rendered once into an offscreen canvas.
     Only the needles, the radar sweep and the read-outs are redrawn per frame. */
  let panelCache = null, panelCacheW = 0, panelCacheH = 0, panelLay = null;

  const GAUGES = [
    { kind: 'asi',  label: 'AIRS' },
    { kind: 'adi',  label: '', big: true },
    { kind: 'alt',  label: 'ALT' },
    { kind: 'hsi',  label: 'HDG' },
    { kind: 'vsi',  label: 'V/S' },
    { kind: 'rpm',  label: 'RPM' },
    { kind: 'fuel', label: 'FUEL' }
  ];

  function buildPanelCache() {
    const panelH = Math.round(H * 0.28);
    const top = H - panelH;
    const r = Math.max(7, Math.min(Math.round(panelH * 0.20), Math.floor(W / 24)));
    const scopeR = Math.round(r * 1.2), scopeX = Math.round(r * 1.5);
    const startX = scopeX + scopeR + r * 1.65;
    const gap = (W - startX - r * 3.8) / (GAUGES.length - 1);
    const cy = top + Math.round(panelH * 0.38);
    const throttleX = W - Math.round(r * 1.5);

    const c = mkCanvas(W * 2, (panelH + 12) * 2);
    const g = c.getContext('2d');
    g.scale(2, 2);
    g.translate(0, 12);
    g.translate(0, -top);                       // draw in screen coordinates

    // --- glare shield: flat slate with a raised centre section ---
    const shield = (inset) => {
      g.beginPath();
      g.moveTo(0, H);
      g.lineTo(0, top + 8 + inset);
      g.lineTo(W * 0.30, top + 2 + inset);
      g.lineTo(W * 0.40, top - 10 + inset);
      g.lineTo(W * 0.60, top - 10 + inset);
      g.lineTo(W * 0.70, top + 2 + inset);
      g.lineTo(W, top + 8 + inset);
      g.lineTo(W, H);
      g.closePath();
    };
    shield(0);
    g.fillStyle = '#333c48';
    g.fill();
    g.strokeStyle = 'rgba(16,22,30,.85)';
    g.lineWidth = 2;
    shield(0);
    g.stroke();
    g.strokeStyle = 'rgba(190,210,235,.18)';
    g.lineWidth = 1;
    g.beginPath();
    g.moveTo(0, top + 9);
    g.lineTo(W * 0.30, top + 3);
    g.lineTo(W * 0.40, top - 9);
    g.lineTo(W * 0.60, top - 9);
    g.lineTo(W * 0.70, top + 3);
    g.lineTo(W, top + 9);
    g.stroke();

    // --- radar bezel ---
    g.fillStyle = '#14181f';
    g.fillRect(scopeX - scopeR * 1.18, cy - scopeR * 1.18, scopeR * 2.36, scopeR * 2.36);
    g.strokeStyle = 'rgba(190,210,235,.22)'; g.lineWidth = 1;
    g.strokeRect(scopeX - scopeR * 1.18, cy - scopeR * 1.18, scopeR * 2.36, scopeR * 2.36);

    // --- gauge faces, ticks and labels ---
    GAUGES.forEach((gg, i) => {
      const x = startX + i * gap + (gg.big ? r * 0.15 : 0);
      drawGaugeFace(g, x, cy, gg.big ? r * 1.2 : r, gg);
    });

    // --- throttle body ---
    const tw = Math.round(r * 1.1 * 0.55);
    g.fillStyle = '#1b2029';
    g.fillRect(throttleX - 3, cy - r * 1.1, 6, r * 2.2);
    for (let k = 0; k < 6; k++) {
      g.fillStyle = 'rgba(190,215,240,.25)';
      g.fillRect(throttleX - tw / 2 + 2, cy - r * 1.1 + 4 + k * (r * 2.2 - 8) / 6, tw - 4, 1);
    }

    panelCache = c; panelCacheW = W; panelCacheH = H;
    panelLay = { panelH, top, r, scopeR, scopeX, gap, startX, cy, throttleX, tw };
  }

  function drawGaugeFace(g, x, y, r, gg) {
    g.save();
    g.fillStyle = '#252d38';
    g.beginPath(); g.arc(x, y, r, 0, TAU); g.fill();
    g.strokeStyle = 'rgba(16,22,30,.9)'; g.lineWidth = 1.5;
    g.beginPath(); g.arc(x, y, r, 0, TAU); g.stroke();
    if (gg.kind === 'adi') {
      g.fillStyle = '#2a323c';
      g.beginPath(); g.arc(x, y, r * 0.86, 0, TAU); g.fill();
    } else {
      g.strokeStyle = '#e6ecf6'; g.lineWidth = 1;
      const n = gg.kind === 'asi' ? 8 : 10;
      for (let i = 0; i < n; i++) {
        const a = (i / n) * TAU - Math.PI / 2;
        const r0 = r * (i % 2 ? 0.70 : 0.80), r1 = r * 0.92;
        g.beginPath();
        g.moveTo(x + Math.cos(a) * r0, y + Math.sin(a) * r0);
        g.lineTo(x + Math.cos(a) * r1, y + Math.sin(a) * r1);
        g.stroke();
      }
    }
    if (gg.label) {
      g.fillStyle = '#8fa0b8';
      g.font = '6px Consolas, monospace';
      g.textAlign = 'center';
      g.fillText(gg.label, x, y + r + 8);
    }
    g.restore();
  }

  /* needle angle for each gauge */
  function gaugeAngle(gg) {
    const kts = plane.kts, hdg = plane.hdg * DEG, vs = plane.vs, alt = plane.altFt;
    if (gg.kind === 'asi') return clamp(kts / 800, 0, 1) * TAU * 0.75 - Math.PI * 0.75;
    if (gg.kind === 'alt') return (alt % 10000) / 10000 * TAU - Math.PI / 2;
    if (gg.kind === 'hsi') return (hdg / 360) * TAU - Math.PI / 2;
    if (gg.kind === 'vsi') return clamp(vs / 3000, -1, 1) * Math.PI * 0.72;
    if (gg.kind === 'rpm') return clamp(kts / 800, 0, 1) * TAU * 0.8;
    if (gg.kind === 'fuel') return clamp(1 - time / 240, 0, 1) * TAU * 0.8;
    return 0;
  }

  function drawPanel(focal, horizonY) {
    if (!panelCache || panelCacheW !== W || panelCacheH !== H) buildPanelCache();
    const L = panelLay;
    ctx.drawImage(panelCache, 0, L.top - 12, W, L.panelH + 12);
    ctx.save();
    ctx.lineWidth = 1;
    // --- repeater tabs ---
    ctx.font = '7px Consolas, monospace';
    ctx.textAlign = 'center';
    const tabY = L.top + 3;
    const tabs = [
      { x: W * 0.42, txt: String(Math.round(plane.altFt / 10)), hot: false },
      { x: W * 0.48, txt: ['N','NE','E','SE','S','SW','W','NW'][Math.round(mod(plane.hdg, TAU) * 8 / TAU) % 8], hot: true },
      { x: W * 0.54, txt: String(Math.round(plane.kts / 10)), hot: false }
    ];
    tabs.forEach(t => {
      const w = 22, h = 9;
      ctx.fillStyle = '#0b0f16'; ctx.fillRect(t.x - w / 2, tabY - h, w, h);
      ctx.strokeStyle = 'rgba(190,215,240,.3)'; ctx.strokeRect(t.x - w / 2, tabY - h, w, h);
      ctx.fillStyle = t.hot ? rgb(PAL.hudGreen) : '#d7e6f4';
      ctx.fillText(t.txt, t.x, tabY - 2);
    });

    ctx.restore();

    // --- live needles ---
    GAUGES.forEach((gg, i) => {
      const x = L.startX + i * L.gap + (gg.big ? L.r * 0.15 : 0);
      const r = gg.big ? L.r * 1.2 : L.r;
      if (gg.kind === 'adi') {
        // artificial horizon: it shows the aircraft's attitude, so a barrel roll
        // tips the horizon right round
        ctx.save();
        ctx.beginPath(); ctx.arc(x, L.cy, r * 0.86, 0, TAU); ctx.clip();
        ctx.translate(x, L.cy);
        ctx.rotate(rollAngle(plane));
        ctx.translate(-x, -L.cy);
        const off = clamp(plane.pitch * DEG / 30, -1, 1) * r * 0.86;
        ctx.fillStyle = '#4e6d9a'; ctx.fillRect(x - r, L.cy - r + off, r * 2, r);
        ctx.fillStyle = '#8a5a34'; ctx.fillRect(x - r, L.cy + off, r * 2, r);
        ctx.strokeStyle = '#e8eef8'; ctx.lineWidth = 1;
        ctx.beginPath(); ctx.moveTo(x - r, L.cy + off); ctx.lineTo(x + r, L.cy + off); ctx.stroke();
        ctx.strokeStyle = '#e2a03c';
        ctx.beginPath();
        ctx.moveTo(x - r * 0.40, L.cy); ctx.lineTo(x - r * 0.16, L.cy);
        ctx.moveTo(x + r * 0.16, L.cy); ctx.lineTo(x + r * 0.40, L.cy);
        ctx.stroke();
        ctx.restore();
      } else {
        const ang = gaugeAngle(gg);
        ctx.strokeStyle = '#f0a23c'; ctx.lineWidth = 1.8;
        ctx.beginPath();
        ctx.moveTo(x, L.cy);
        ctx.lineTo(x + Math.cos(ang) * r * 0.74, L.cy + Math.sin(ang) * r * 0.74);
        ctx.stroke();
        ctx.fillStyle = '#f0a23c';
        ctx.beginPath(); ctx.arc(x, L.cy, 1.6, 0, TAU); ctx.fill();
      }
    });

    // --- live radar ---
    drawScope(L.scopeX, L.cy, L.scopeR);

    // --- throttle handle ---
    const t = clamp(plane.boost, 0, 1);
    const ky = L.cy + L.r * 1.1 - 6 - t * (L.r * 2.2 - 14);
    ctx.fillStyle = '#d8c9a4';
    ctx.fillRect(L.throttleX - L.tw / 2 - 3, ky - 2, L.tw + 6, 4);
    ctx.fillStyle = '#e2a03c';
    ctx.fillRect(L.throttleX - L.tw / 2 - 3, ky - 2, 3, 4);

    // --- digital readouts ---
    const boxY = H - 7;
    const boxes = [
      { x: W * 0.26,  txt: String(Math.round(plane.altFt)).padStart(5, '0') },
      { x: W * 0.42,  txt: 'HDG' + String(Math.round(mod(plane.hdg * DEG, 360))).padStart(3, '0') },
      { x: W * 0.58,  txt: (plane.vs >= 0 ? '+' : '') + Math.round(plane.vs) },
      { x: W * 0.74,  txt: clockText() }
    ];
    ctx.font = '7px Consolas, monospace';
    ctx.textAlign = 'center';
    boxes.forEach(b => {
      const w = 48, h = 10;
      ctx.fillStyle = '#0b0f16';
      ctx.fillRect(b.x - w / 2, boxY - h, w, h);
      ctx.strokeStyle = 'rgba(190,215,240,.32)';
      ctx.strokeRect(b.x - w / 2, boxY - h, w, h);
      ctx.fillStyle = '#cfe4a8';
      ctx.fillText(b.txt, b.x, boxY - 2);
    });
  }

  function clockText() {
    const t0 = 17 * 3600 + 15 * 60 + 31 + time;
    const h = Math.floor(t0 / 3600) % 24, m = Math.floor(t0 / 60) % 60, s = Math.floor(t0) % 60;
    const p = n => String(n).padStart(2, '0');
    return `${p(h)}:${p(m)}:${p(s)}`;
  }

  function drawScope(x, y, r) {
    const g = ctx;
    g.save();
    // square black bezel around the round scope, as in the original panel
    g.fillStyle = '#14181f';
    g.fillRect(x - r * 1.18, y - r * 1.18, r * 2.36, r * 2.36);
    g.strokeStyle = 'rgba(190,210,235,.22)'; g.lineWidth = 1;
    g.strokeRect(x - r * 1.18, y - r * 1.18, r * 2.36, r * 2.36);
    g.beginPath(); g.arc(x, y, r, 0, TAU); g.clip();
    g.fillStyle = '#3a2a12'; g.fillRect(x - r, y - r, r * 2, r * 2);
    const grd = g.createRadialGradient(x, y, 0, x, y, r);
    grd.addColorStop(0, 'rgba(226,160,60,.35)');
    grd.addColorStop(1, 'rgba(226,160,60,0)');
    g.fillStyle = grd; g.fillRect(x - r, y - r, r * 2, r * 2);
    g.strokeStyle = 'rgba(226,160,60,.45)';
    g.beginPath(); g.arc(x, y, r * 0.62, 0, TAU); g.stroke();
    // sweep
    const a = (time * 1.6) % TAU;
    g.strokeStyle = 'rgba(240,190,90,.85)';
    g.beginPath(); g.moveTo(x, y);
    g.lineTo(x + Math.cos(a) * r, y + Math.sin(a) * r); g.stroke();
    // blips
    targets.forEach(t => {
      if (!t.alive) return;
      const dx = t.x - plane.x, dy = t.y - plane.y;
      const d = Math.hypot(dx, dy);
      if (d > 900) return;
      const fx = Math.sin(plane.hdg), fy = -Math.cos(plane.hdg);
      const rx = Math.cos(plane.hdg), ry = Math.sin(plane.hdg);
      const fwd = dx * fx + dy * fy, lat = dx * rx + dy * ry;
      const px = x + (lat / 900) * r, py = y - (fwd / 900) * r;
      if (Math.hypot(px - x, py - y) > r * 0.9) return;
      g.fillStyle = '#e2a03c';
      g.fillRect(px - 1, py - 1, 2, 2);
    });
    g.restore();
    g.strokeStyle = '#14181f'; g.lineWidth = 1.5;
    g.beginPath(); g.arc(x, y, r, 0, TAU); g.stroke();
  }

  function drawThrottle(x, y, h) {
    const g = ctx;
    const w = Math.round(h * 0.55);
    g.fillStyle = '#12171f';
    g.fillRect(x - w / 2, y - h, w, h * 2);
    g.strokeStyle = '#5d6a80';
    g.strokeRect(x - w / 2, y - h, w, h * 2);
    for (let i = 0; i < 6; i++) {
      g.fillStyle = 'rgba(190,215,240,.25)';
      g.fillRect(x - w / 2 + 2, y - h + 4 + i * (h * 2 - 8) / 6, w - 4, 1);
    }
    const t = clamp(plane.boost, 0, 1);
    const ky = y + h - 6 - t * (h * 2 - 14);
    g.fillStyle = '#1b2029';
    g.fillRect(x - 3, y - h, 6, h * 2);
    g.fillStyle = '#d8c9a4';
    g.fillRect(x - w / 2 - 3, ky - 2, w + 6, 4);
    g.fillStyle = '#e2a03c';
    g.fillRect(x - w / 2 - 3, ky - 2, 3, 4);
  }

  /* canopy frame (cockpit view) */
  function drawCanopy(top) {
    const g = ctx;
    g.save();
    const t = Math.max(10, Math.round(W * 0.022));
    // left strut
    g.fillStyle = '#2c3444';
    g.beginPath();
    g.moveTo(0, top); g.lineTo(t * 1.4, top);
    g.lineTo(t * 0.8, H); g.lineTo(0, H);
    g.closePath(); g.fill();
    // right strut
    g.beginPath();
    g.moveTo(W, top); g.lineTo(W - t * 1.4, top);
    g.lineTo(W - t * 0.8, H); g.lineTo(W, H);
    g.closePath(); g.fill();
    // diagonal A-pillars
    g.fillStyle = '#39435a';
    g.beginPath();
    g.moveTo(t * 1.2, top); g.lineTo(t * 3.2, top);
    g.lineTo(t * 0.9, H * 0.62); g.lineTo(t * 0.2, H * 0.62);
    g.closePath(); g.fill();
    g.beginPath();
    g.moveTo(W - t * 1.2, top); g.lineTo(W - t * 3.2, top);
    g.lineTo(W - t * 0.9, H * 0.62); g.lineTo(W - t * 0.2, H * 0.62);
    g.closePath(); g.fill();
    g.restore();
  }

  /* smoke puffs and blasts, drawn in both the top-down and the 3D cameras */
  function drawSmokeOverhead() {
    for (const s of smoke) {
      const sx = mod(s.x - plane.x + W / 2, WORLD), sy = mod(s.y - plane.y + H / 2, WORLD);
      if (sx > W || sy > H) continue;
      const a = clamp(s.life, 0, 1) * 0.85;
      const r = Math.max(1, Math.round(s.r));
      ctx.fillStyle = `rgba(232,238,248,${a.toFixed(3)})`;
      ctx.fillRect(Math.round(sx - r / 2), Math.round(sy - r / 2), r, r);
    }
  }
  function drawSmokeChase(camX, camY, camZ, yaw, pitch, focal, horizonY, roll = 0) {
    for (const s of smoke) {
      const p = worldToScreen(s.x, s.y, s.z, camX, camY, camZ, yaw, pitch, focal, horizonY, roll);
      if (!p || p.x < -20 || p.x > W + 20 || p.y < -20 || p.y > H + 20) continue;
      const a = clamp(s.life, 0, 1) * 0.85;
      const r = Math.max(1, Math.round(s.r));
      ctx.fillStyle = `rgba(232,238,248,${a.toFixed(3)})`;
      ctx.fillRect(Math.round(p.x - r), Math.round(p.y - r), r * 2, r * 2);
    }
  }
  function blastPuffs(e) {
    const out = [];
    const seed = Math.floor(e.seed);
    for (let i = 0; i < 16; i++) {
      const a = hash2(i, seed, 5) * TAU;
      const d = hash2(i, seed, 9);
      const sz = 2 + hash2(i, seed, 13) * 5;
      out.push({ a, d, sz });
    }
    return out;
  }
  function drawExplosionsOverhead() {
    for (const e of explosions) {
      const sx = mod(e.x - plane.x + W / 2, WORLD), sy = mod(e.y - plane.y + H / 2, WORLD);
      if (sx > W || sy > H) continue;
      const rad = (1 - e.life) * 30;
      ctx.fillStyle = `rgba(242,138,44,${(e.life * 0.55).toFixed(3)})`;
      ctx.beginPath(); ctx.arc(sx, sy, rad * 0.75, 0, TAU); ctx.fill();
      ctx.fillStyle = `rgba(248,224,112,${(e.life * 0.85).toFixed(3)})`;
      for (const q of blastPuffs(e)) {
        const d = q.d * rad;
        ctx.fillRect(Math.round(sx + Math.cos(q.a) * d - q.sz / 2),
                     Math.round(sy + Math.sin(q.a) * d - q.sz / 2), q.sz, q.sz);
      }
    }
  }
  function drawExplosionsChase(camX, camY, camZ, yaw, pitch, focal, horizonY, roll = 0) {
    for (const e of explosions) {
      const p = worldToScreen(e.x, e.y, e.z, camX, camY, camZ, yaw, pitch, focal, horizonY, roll);
      if (!p || p.x < -60 || p.x > W + 60 || p.y < -60 || p.y > H + 60) continue;
      const rad = (1 - e.life) * 30;
      ctx.fillStyle = `rgba(242,138,44,${(e.life * 0.55).toFixed(3)})`;
      ctx.beginPath(); ctx.arc(p.x, p.y, rad * 0.75, 0, TAU); ctx.fill();
      ctx.fillStyle = `rgba(248,224,112,${(e.life * 0.85).toFixed(3)})`;
      for (const q of blastPuffs(e)) {
        const d = q.d * rad;
        ctx.fillRect(Math.round(p.x + Math.cos(q.a) * d - q.sz / 2),
                     Math.round(p.y + Math.sin(q.a) * d - q.sz / 2), q.sz, q.sz);
      }
    }
  }

  /* ---------------------------------------------------------- game loop --- */
  plane.altFt = 3000;
  plane.kts = 430;
  plane.vs = 0;

  function update(dt) {
    time += dt;

    /* ---- steering ---- */
    const arrows = keys.arrowright || keys.arrowleft || keys.arrowdown || keys.arrowup;
    const mx = arrows ? (keys.arrowright || 0) - (keys.arrowleft || 0) : clamp((mouse.x - W / 2) / (W * 0.42), -1, 1);
    const my = arrows ? (keys.arrowdown || 0) - (keys.arrowup || 0) : clamp((mouse.y - H / 2) / (H * 0.42), -1, 1);
    const { turn, pitch } = updateControls(plane, dt, mx, my, plane.boostHeld || keys.shift);
    plane.hdg += turn * 1.55 * dt;
    const climbRate = 46;  // texels/s

    /* ---- movement ---- */
    const fx = Math.sin(plane.hdg), fy = -Math.cos(plane.hdg);
    plane.x += fx * plane.speed * dt;
    plane.y += fy * plane.speed * dt;
    plane.x = mod(plane.x, WORLD); plane.y = mod(plane.y, WORLD);

    /* ---- vertical ---- */
    // a barrel roll costs lift: the jet sinks a little while it is rolling
    const rollSink = plane.roll >= 0 ? -150 : 0;
    plane.vs = lerp(plane.vs, pitch * climbRate * 1.6 + rollSink, 1 - Math.pow(0.02, dt));
    plane.alt += (plane.vs / 12) * dt;
    // Terrain clearance is flown the way a pilot would: climb at the slowest
    // constant rate that still clears the drawn surface by the time the jet gets
    // there.  The old controller switched a fixed 90 texel/s climb on and off
    // whenever the aircraft dropped below the look-ahead envelope; every switch
    // reversed the apparent vertical motion of the peaks, which read as the summit
    // bouncing up and down.  A continuous, acceleration-limited rate keeps vertical
    // speed smooth, so the horizon slides instead of stepping.
    const surface = (sx, sy) => Math.max(0, WorldRenderer.renderHeightAt(sx, sy));
    const CLEARANCE = 18;                     // texels kept between jet and surface
    const TERRAIN_CLIMB_MAX = 70;             // texels/s of automatic clearance climb
    const CLIMB_ACCEL = 140;                  // texels/s^2, keeps climb speed continuous
    let wantRate = 0;
    const requireRate = (sx, sy, dist) => {
      const need = surface(sx, sy) + CLEARANCE;
      if (need <= plane.alt) return;
      const travel = Math.max(dist, 1) / Math.max(plane.speed, 1);
      const rate = (need - plane.alt) / Math.max(travel, 0.55);
      if (rate > wantRate) wantRate = rate;
    };
    requireRate(plane.x, plane.y, 0.5);
    for (let d = 20; d <= 360; d += 20) requireRate(plane.x + fx * d, plane.y + fy * d, d);
    // The chase boom hangs 250 units behind the jet and has to collapse whenever the
    // ground back there is higher than the jet, which dollies the whole camera forward
    // in a single frame. Holding the jet above the ground it has just crossed keeps the
    // boom at full length instead.
    for (let d = 10; d <= 250; d += 10) requireRate(plane.x - fx * d, plane.y - fy * d, d);
    wantRate = clamp(wantRate, 0, TERRAIN_CLIMB_MAX);
    if (wantRate > 0 && plane.vs < 0) plane.vs = 0;
    plane.climbRate += clamp(wantRate - plane.climbRate, -CLIMB_ACCEL * dt, CLIMB_ACCEL * dt);
    plane.alt += plane.climbRate * dt;
    // hard floor: the eye must never dip into the drawn surface
    const floorAlt = surface(plane.x, plane.y) + 8;
    if (plane.alt < floorAlt) {
      plane.alt = floorAlt;
      if (plane.climbRate < 0) plane.climbRate = 0;
    }
    plane.alt = clamp(plane.alt, 30, 300);
    plane.altFt = 400 + plane.alt * 70;
    plane.kts = Math.round(plane.speed * 2.7 + plane.boost * 70);

    pushTrail();

    /* ---- missiles ---- */
    for (const m of missileList) {
      m.life += dt;
      let dirx, diry;
      if (m.target && m.target.alive) {
        const dx = m.target.x - m.x, dy = m.target.y - m.y;
        const d = Math.hypot(dx, dy) || 1;
        const want = Math.atan2(dx, -dy);
        let diff = mod(want - m.hdg + Math.PI, TAU) - Math.PI;
        m.hdg += clamp(diff, -2.4 * dt, 2.4 * dt);
        m.x += Math.sin(m.hdg) * m.spd * dt;
        m.y += -Math.cos(m.hdg) * m.spd * dt;
        if (d < m.spd * dt + 12) {
          boom(m.x, m.y, m.target.z);
          m.target.alive = false;
          m.target.hp--;
          if (m.target.hp <= 0) { plane.kills++; }
          else { m.target.alive = true; }
          plane.hits++;
          m.alive = false;
        }
      } else {
        m.x += Math.sin(m.hdg) * m.spd * dt;
        m.y += -Math.cos(m.hdg) * m.spd * dt;
        m.spd *= (1 - 0.25 * dt);
        if (m.life > 5) m.alive = false;
      }
      m.x = mod(m.x, WORLD); m.y = mod(m.y, WORLD);
      // smoke trail
      if (Math.random() < 0.9) {
        smoke.push({ x: m.x, y: m.y, z: m.z, life: 1, r: 2 + Math.random() * 2 });
      }
    }
    missileList = missileList.filter(m => m.alive);

    /* ---- particles ---- */
    smoke.forEach(s => { s.life -= dt * 0.45; s.r += dt * 5; });
    smoke = smoke.filter(s => s.life > 0);
    explosions.forEach(e => { e.life -= dt * 1.5; });
    explosions = explosions.filter(e => e.life > 0);

    hudFlash = Math.max(0, hudFlash - dt);
    camShake = Math.max(0, camShake - dt * 2);
    audio.engine(plane.kts, plane.boost);
  }

  function boom(x, y, z) {
    explosions.push({ x, y, z: z || 0, life: 1, seed: Math.random() * 1000 });
    audio.boom();
    camShake = Math.min(1, camShake + 0.5);
  }

  /* ---------------------------------------------------------- rendering --- */
  // Also handles switching to Canvas 2D after a lost WebGL context.
  function prepareFallback() {
    if (!treeSprites) {
      buildFlowField();
      buildMountains();
      buildClouds();
      buildTreeSprites();
    }
    for (const c of clouds) {
      c.x = mod(c.x0 + ENV.wind * time * 0.30, WORLD);
      c.y = mod(c.y0 + ENV.wind * time * 0.11, WORLD);
    }
  }
  function render() {
    ctx.setTransform(2, 0, 0, 2, 0, 0);
    ctx.imageSmoothingEnabled = true;
    ctx.clearRect(0, 0, W, H);

    const shake = camShake > 0 ? (Math.random() - 0.5) * camShake * 4 : 0;

    if (camMode === CAM.OVERHEAD) {
      const world3D = WorldRenderer.render(time, plane.x, plane.y, 720, 0, 0, W * FOCAL, true);
      if (!world3D) {
        prepareFallback();
        WorldRenderer.hide();
        renderOverhead();
        drawTreesOverhead();
        drawCloudsOverhead();
      }
      drawSmokeOverhead();
      drawExplosionsOverhead();
      drawTrails();
      drawTargetsOverhead();
      drawTopJet();
    } else if (camMode === CAM.CHASE) {
      const focal = W * FOCAL;
      const yaw = plane.hdg;
      const camPitch = MOUNT - clamp(plane.pitch, -0.30, 0.30);
      const horizonY = Math.round(H / 2 - focal * Math.tan(camPitch));
      const camDist = chaseCameraDistance(plane.x, plane.y, plane.alt, yaw);
      const camX = plane.x - Math.sin(yaw) * camDist;
      const camY = plane.y + Math.cos(yaw) * camDist;
      const camAlt = plane.alt;              // shorten the boom; never hop over a ridge
      const world3D = WorldRenderer.render(time, camX, camY, camAlt, yaw, camPitch, focal);
      if (!world3D) {
        prepareFallback();
        renderSky(horizonY);
        renderGround(camX, camY, yaw, horizonY, focal, camAlt, camPitch);
        renderHorizonHaze(horizonY);
        renderMountains(horizonY, camX, camY, yaw, focal, camAlt);
        drawCloudsChase(camX, camY, camAlt, yaw, 0, focal, horizonY);
        drawTreesChase(camX, camY, camAlt, yaw, focal, horizonY);
      }
      const entityPitch = world3D ? camPitch : 0;
      const entityHorizon = world3D ? H / 2 : horizonY;
      const entityCamZ = world3D ? WorldRenderer.stats().cameraAlt : camAlt;
      drawTargetsChase(camX, camY, entityCamZ, yaw, entityPitch, focal, entityHorizon);
      drawSmokeChase(camX, camY, entityCamZ, yaw, entityPitch, focal, entityHorizon);
      drawExplosionsChase(camX, camY, entityCamZ, yaw, entityPitch, focal, entityHorizon);
      drawMissilesChase(camX, camY, entityCamZ, yaw, entityPitch, focal, entityHorizon);
      // No painted shadow blob under the jet: it was fixed to a screen position
      // and read as a grey patch lying on the terrain.
      ctx.save();
      ctx.translate(shake, 0);
      drawTrailsChase();
      drawChaseJet();
      ctx.restore();
    } else {
      /* ---- COCKPIT ---- */
      const focal = W * FOCAL;
      const yaw = plane.hdg;
      const pitch = -clamp(plane.pitch, -0.30, 0.30);
      const camPitch = MOUNT + pitch;
      const horizonY = Math.round(H / 2 - focal * Math.tan(camPitch));
      const camX = plane.x, camY = plane.y, camZ = plane.alt + 4;
      // in the cockpit the camera is part of the jet, so a barrel roll turns the
      // whole world with the pilot
      const world3D = WorldRenderer.render(time, camX, camY, camZ, yaw, camPitch, focal, false, rollAngle(plane));
      if (!world3D) {
        prepareFallback();
        renderSky(horizonY);
        renderGround(camX, camY, yaw, horizonY, focal, plane.alt, camPitch);
        renderHorizonHaze(horizonY);
        renderMountains(horizonY, camX, camY, yaw, focal, plane.alt);
        drawCloudsChase(camX, camY, camZ, yaw, pitch, focal, horizonY);
        drawTreesChase(camX, camY, plane.alt, yaw, focal, horizonY);
      }
      const entityPitch = world3D ? camPitch : pitch;
      const entityHorizon = world3D ? H / 2 : horizonY;
      const entityCamZ = world3D ? WorldRenderer.stats().cameraAlt : camZ;
      drawSmokeChase(camX, camY, entityCamZ, yaw, entityPitch, focal, entityHorizon, world3D ? rollAngle(plane) : 0);
      drawExplosionsChase(camX, camY, entityCamZ, yaw, entityPitch, focal, entityHorizon, world3D ? rollAngle(plane) : 0);
      drawHudGreen(camX, camY, entityCamZ, yaw, pitch, focal, horizonY, true, camPitch, world3D ? rollAngle(plane) : 0);
      drawCanopy(0);
      drawPanel(focal, horizonY);
    }
  }

  /* entities projected into screen space for the 3D-ish cameras */
  function drawTargetsChase(camX, camY, camZ, yaw, pitch, focal, horizonY, roll = 0) {
    for (const t of targets) {
      if (!t.alive) continue;
      const p = worldToScreen(t.x, t.y, t.z, camX, camY, camZ, yaw, pitch, focal, horizonY, roll);
      if (!p || p.x < -40 || p.x > W + 40 || p.y < -40 || p.y > H + 40) continue;
      const s = clamp(500 / p.d, 0.25, 2.4);
      ctx.save();
      ctx.translate(p.x, p.y);
      ctx.scale(s, s);
      paintTarget(ctx, t);
      ctx.restore();
    }
  }
  function drawMissilesChase(camX, camY, camZ, yaw, pitch, focal, horizonY, roll = 0) {
    for (const m of missileList) {
      const p = worldToScreen(m.x, m.y, m.z, camX, camY, camZ, yaw, pitch, focal, horizonY, roll);
      if (!p) continue;
      const s = clamp(600 / p.d, 0.3, 3);
      ctx.fillStyle = '#e8eef8';
      ctx.fillRect(p.x - s, p.y - s, s * 2, s * 2);
    }
  }
  // The chase jet is screen-anchored. Measure its recent path in the same
  // frame, taking the short displacement across the repeating map seam.
  function drawTrailsChase() {
    const rx = Math.cos(plane.hdg), ry = Math.sin(plane.hdg);
    ctx.save();
    ctx.strokeStyle = '#ecf4fc';
    ctx.lineWidth = 0.8;
    for (const side of [-1, 1]) {
      let lastX, lastY;
      for (let i = trails.length - 1; i >= 0; i--) {
        const t = trails[i], age = time - t.time;
        if (age > 0.52) break;
        const dx = mod(t.x - plane.x + WORLD / 2, WORLD) - WORLD / 2;
        const dy = mod(t.y - plane.y + WORLD / 2, WORLD) - WORLD / 2;
        const back = dy * rx - dx * ry;
        const x = W * 0.5 + dx * rx + dy * ry + t.rootX + side * t.tipX * (1 + back * 0.004);
        const y = Math.round(H * 0.68) + t.rootY + side * t.tipY + back * 0.82;
        if (lastX !== undefined) {
          ctx.globalAlpha = (1 - age / 0.52) ** 2 * (0.32 + plane.boost * 0.3);
          ctx.beginPath(); ctx.moveTo(lastX, lastY); ctx.lineTo(x, y); ctx.stroke();
        }
        lastX = x; lastY = y;
      }
    }
    ctx.restore();
  }
  function drawTargetsOverhead() {
    for (const t of targets) {
      if (!t.alive) continue;
      const sx = mod(t.x - plane.x + W / 2, WORLD);
      const sy = mod(t.y - plane.y + H / 2, WORLD);
      if (sx > W || sy > H) continue;
      ctx.save();
      ctx.translate(sx, sy);
      ctx.rotate(plane.hdg);
      paintTarget(ctx, t);
      ctx.restore();
    }
  }


  // Send only visible changes to Preact. Animation stays on the two canvases.
  let flight;
  function publishFlight() {
    const heading = Math.round(mod(plane.hdg * DEG, 360)) % 360;
    if (flight && flight.heading === heading && flight.speed === plane.kts && flight.cam === camMode) return;
    flight = { cam: camMode, heading, speed: plane.kts };
    onFlight(flight);
  }

  let frame;
  function loop(t) {
    const now = t / 1000;
    const dt = Math.min(0.05, now - lastT || 0.016);
    lastT = now;
    if (!frozen) update(dt);
    if (!window.__duskHold) render();
    publishFlight();
    frame = requestAnimationFrame(loop);
  }

  WorldRenderer.init();
  resize();
  publishFlight();
  console.log('DUSK PATROL: world generated in', Math.round(performance.now() - t0), 'ms');
  frame = requestAnimationFrame(loop);

  /* ------------------------------------------------ deterministic pose hook --- */
  /* Used by tools/regress.mjs to place the aircraft at an exact state and
     render one frame, so visual regressions can be compared like for like. */
  window.__dusk = {
    pose(o) {
      frozen = true;
      if (o.live) frozen = false;
      if (o.cam !== undefined) camMode = o.cam;
      if (o.x !== undefined) plane.x = o.x;
      if (o.y !== undefined) plane.y = o.y;
      if (o.hdg !== undefined) plane.hdg = o.hdg;
      if (o.alt !== undefined) { plane.alt = o.alt; plane.climbRate = 0; }
      if (o.pitch !== undefined) plane.pitch = o.pitch;
      if (o.speed !== undefined) plane.speed = o.speed;
      if (o.boost !== undefined) plane.boost = o.boost;
      if (o.time !== undefined) time = o.time;
      if (o.mouse) { mouse.x = o.mouse[0]; mouse.y = o.mouse[1]; }
      // Test-only: pin the barrel roll at a given turn of the jet (0..1 = one
      // full roll), so a capture can show the roll frame by frame.
      if (o.roll !== undefined) {
        if (o.roll < 0) { plane.roll = -1; plane.rollT = 0; }
        else { plane.roll = o.roll; plane.rollT = o.roll; plane.rollDir = o.rollDir || 1; }
      }
      trails.length = 0; smoke.length = 0; explosions.length = 0; missileList.length = 0;
      // Deterministic captures default to a clean history so a single pose() call
      // equals the raw scene; tools that measure real motion pass keepHistory:true.
      WorldRenderer.resetHistory(!!o.keepHistory);
      publishFlight();
      render();
    },
    unfreeze() { frozen = false; },
    // Test-only: drive the real update()/render() with a fixed step so a capture
    // sequence sees exactly the game's own physics, not a tool-side replica.
    step(dt, n) {
      frozen = true;
      const h = dt || 1 / 60;
      for (let i = 0, c = n || 1; i < c; i++) update(h);
    },
    draw() { render(); },
    // Test-only: push the analogue stick without touching the pose, so a capture
    // sequence can replay a scripted cursor path through the real update().
    input(x, y) { mouse.x = x; mouse.y = y; },
    state() { return { cam: camMode, x: plane.x, y: plane.y, alt: plane.alt, hdg: plane.hdg, pitch: plane.pitch, speed: plane.speed, time, frozen, roll: plane.roll, shoal: shoalMask.length }; },
    renderer() { return WorldRenderer.stats(); },
    terrainHeight(x, y) { return terrainHeightAt(x, y); },
    renderHeight(x, y) { return WorldRenderer.renderHeightAt ? WorldRenderer.renderHeightAt(x, y) : terrainHeightAt(x, y); },
    counts() {
      let w = 0, sh = 0;
      for (let i = 0; i < waterMask.length; i++) { if (waterMask[i]) w++; if (shoalMask[i]) sh++; }
      return { water: w, shoal: sh, wave: waveMask.reduce((a, b) => a + b, 0) };
    },
    // Test-only: the tree table, so a probe can work out on its own when a tree
    // reaches the edge of its range (where it used to pop into being).
    treeTable() { return trees.map(t => ({ x: t.x, y: t.y, z: t.z, h: t.h, r: t.r, kind: t.kind, tint: t.tint })); }
  };

  return {
    resize, cycleCam, startRoll, fireMissile,
    steer(x, y) { mouse.x = x * W; mouse.y = y * H; },
    boost(held) { plane.boostHeld = held; },
    key(k, down) {
      keys[k] = Number(down);
      if (down && k.startsWith('arrow')) { mouse.x = W / 2; mouse.y = H / 2; }
    },
    clearInput() { keys = {}; plane.boostHeld = false; },
    toggleSound() { return audio.toggle(); },
    destroy() {
      cancelAnimationFrame(frame);
      audio.ctx?.close();
      delete window.__dusk;
    }
  };
}
