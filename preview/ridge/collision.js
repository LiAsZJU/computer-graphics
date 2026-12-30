// A forward crossing has a unique intersection with the oriented plane.
// Only (a,b] counts so a frame ending on the plane triggers exactly once.
export function crossing(a, b, { center: c, normal: n, radius }) {
  const distance = p => (p.x-c.x)*n.x + (p.y-c.y)*n.y + (p.z-c.z)*n.z;
  const from = distance(a), to = distance(b);
  if (from >= 0 || to < 0) return null;
  const t = from / (from-to);
  const x = a.x-c.x + (b.x-a.x)*t;
  const y = a.y-c.y + (b.y-a.y)*t;
  const z = a.z-c.z + (b.z-a.z)*t;
  return { t, inside: x*x + y*y + z*z <= radius*radius };
}

// A small clearance accounts for the fuselage below its reference point.
const belly = 2;

export function terrainHit(a, b, elevation) {
  const dx = b.x-a.x, dy = b.y-a.y, dz = b.z-a.z;
  const count = Math.max(1, Math.ceil(Math.hypot(dx,dz)/2));
  const clearance = t => a.y + t*dy - elevation(a.x+t*dx, a.z+t*dz) - belly;
  let last = clearance(0);
  if (last <= 0) return 0;
  for (let i = 1; i <= count; i++) {
    const current = clearance(i/count);
    if (current <= 0) return (i-1 + last/(last-current))/count;
    last = current;
  }
  return Infinity;
}
