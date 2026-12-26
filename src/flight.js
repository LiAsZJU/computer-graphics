import { clamp, lerp, TAU } from './math.js';

export function beginRoll(plane, direction) {
  if (plane.roll >= 0) return;
  plane.roll = plane.rollT = 0;
  plane.rollDir = direction;
}

export function rollAngle(plane) {
  return plane.roll >= 0 ? plane.rollT * TAU * plane.rollDir : 0;
}

function axis(value) {
  const magnitude = clamp((Math.abs(value) - .08) / .92, 0, 1);
  return Math.sign(value) * magnitude;
}

// Common stick response, roll timing and throttle for both renderers.
export function updateControls(plane, dt, horizontal, vertical, boost) {
  const turn = axis(horizontal), pitch = -axis(vertical);
  plane.pitch = lerp(plane.pitch, pitch * .32, 1 - .001 ** dt);
  plane.bank = lerp(plane.bank, turn * 1.55 * .42, 1 - .002 ** dt);
  if (plane.roll >= 0) {
    plane.rollT += dt * .95;
    plane.roll = plane.rollT;
    if (plane.rollT >= 1) { plane.roll = -1; plane.rollT = 0; }
  }
  plane.boost = lerp(plane.boost, boost ? 1 : 0, 1 - .001 ** dt);
  plane.speed = lerp(plane.speed, 165 + plane.boost * 105, 1 - .05 ** dt);
  return { turn, pitch };
}
