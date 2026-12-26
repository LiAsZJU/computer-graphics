const TAU = Math.PI * 2;
const clamp = (v, a, b) => v < a ? a : v > b ? b : v;
const lerp  = (a, b, t) => a + (b - a) * t;
const smooth= t => t * t * (3 - 2 * t);
const smoothstep = (a, b, x) => smooth(clamp((x - a) / (b - a), 0, 1));
const mod   = (a, n) => ((a % n) + n) % n;
const DEG   = 180 / Math.PI;

function hash2(x, y, s) {
  let h = Math.imul(x | 0, 374761393) ^ Math.imul(y | 0, 668265263) ^ Math.imul(s | 0, 1274126177);
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  return ((h ^ (h >>> 16)) >>> 0) / 4294967295;
}
/* periodic value noise: tiles every `per` units */
function vnoise(x, y, per, t) {
  const xi = Math.floor(x), yi = Math.floor(y);
  const xf = x - xi, yf = y - yi;
  const u = smooth(xf), v = smooth(yf);
  const x0 = mod(xi, per), x1 = x0 + 1 === per ? 0 : x0 + 1;
  const y0 = mod(yi, per), y1 = y0 + 1 === per ? 0 : y0 + 1;
  const r0 = y0 * per, r1 = y1 * per;
  const a = t[r0 + x0], b = t[r0 + x1];
  const c = t[r1 + x0], d = t[r1 + x1];
  return (a + (b - a) * u) * (1 - v) + (c + (d - c) * u) * v;
}
// Build each octave once, outside the million-texel sampling loop.
function makeFbm(period, octaves, seed) {
  const tables = [];
  let norm = 0;
  for (let i = 0; i < octaves; i++) {
    const per = period << i;
    const table = new Float32Array(per * per);
    for (let y = 0; y < per; y++)
      for (let x = 0; x < per; x++) table[y * per + x] = hash2(x, y, seed + i * 7919);
    tables.push(table);
    norm += 1 / (1 << i);
  }
  return (x, y) => {
    let sum = 0;
    for (let i = 0; i < octaves; i++) {
      const freq = 1 << i;
      sum += vnoise(x * freq, y * freq, period * freq, tables[i]) / freq;
    }
    return sum / norm;
  };
}

/* Screen offset of a layer that stands at world azimuth `az` and distance
   `dist`, seen from (camX, camY) looking along `yaw`. This is real
   parallax: turn the aircraft and the ranges slide past correctly. */
function layerShift(az, dist, camX, camY, yaw, focal) {
  const lx = Math.sin(az) * dist, ly = -Math.cos(az) * dist;
  const vx = lx - camX, vy = ly - camY;
  const fwdX = Math.sin(yaw), fwdY = -Math.cos(yaw);
  const rgtX = Math.cos(yaw), rgtY = Math.sin(yaw);
  const f = vx * fwdX + vy * fwdY;
  const r = vx * rgtX + vy * rgtY;
  if (f <= 1) return 0;
  return Math.atan2(r, f) * focal;
}


export { TAU, DEG, clamp, lerp, smooth, smoothstep, mod, hash2, makeFbm, layerShift };
