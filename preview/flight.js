import * as T from 'three';
import { updateControls, rollAngle } from '../src/flight.js';
import { clamp, DEG, lerp, mod } from '../src/math.js';

export function launch() {
  const hdg = Math.PI + .095;
  return {
    x: 240, z: -2750, alt: 1450, hdg, bank: 0, pitch: 0, roll: -1,
    speed: 165, boost: 0, kts: 430, climb: 0, returning: false,
    yaw: hdg, tilt: 0, view: 0, paused: false
  };
}

export function advance(p, dt, horizontal, vertical, boost, elevation) {
  // Bank back towards the valley before the edge of the finite survey.
  if (Math.hypot(p.x, p.z) > 7600) p.returning = true;
  if (p.returning) {
    const error = Math.atan2(-p.x, p.z) - p.hdg;
    const angle = Math.atan2(Math.sin(error), Math.cos(error));
    horizontal = clamp(angle * 2, -1, 1);
    if (Math.abs(angle) < .14) p.returning = false;
  }
  updateControls(p, dt, horizontal, vertical, boost);
  p.kts = 430 + (p.speed - 165) * 330 / 105;
  const speed = p.kts * .514444;
  p.hdg += Math.tan(p.bank) * .83 * dt * (430 / p.kts);
  const dx = Math.sin(p.hdg), dz = -Math.cos(p.hdg);
  const travel = speed * Math.cos(p.pitch) * dt;
  p.x += dx * travel;
  p.z += dz * travel;

  // Look ahead along the flight path. No mesh raycasts or GPU readback.
  const ground = elevation(p.x, p.z);
  let minimum = (ground + 65 - p.alt) / .5;
  for (let d = 20; d <= speed * 3.5; d += 20) {
    const ridge = elevation(p.x + dx*d, p.z + dz*d);
    minimum = Math.max(minimum, (ridge + 75 - p.alt) / Math.max(.25, d/speed));
  }
  const requested = speed * Math.sin(p.pitch) - (p.roll >= 0 ? 13 : 0);
  p.assist = minimum > requested + 1;
  p.climb = lerp(p.climb, Math.max(requested, minimum), 1 - Math.exp(-7*dt));
  const floor = Math.max(ground, elevation(p.x - dx*32, p.z - dz*32),
    elevation(p.x + dx*10, p.z + dz*10)) + 30;
  p.alt = clamp(p.alt + p.climb * dt, floor, 6000);
  p.agl = p.alt - ground;
  p.tilt = lerp(p.tilt, clamp(Math.atan2(p.climb, speed), -.36, .65), 1 - Math.exp(-8*dt));
  p.yaw = lerp(p.yaw, p.hdg, 1 - Math.exp(-8*dt));
  p.heading = Math.round(mod(p.hdg * DEG, 360)) % 360;
}

export function follow(p, jet, camera) {
  jet.position.set(p.x, p.alt, p.z);
  jet.rotation.set(p.tilt, -p.hdg, -p.bank - rollAngle(p), 'YXZ');
  if (p.view === 1) {
    camera.position.set(0, 1.19, -5.94).applyQuaternion(jet.quaternion).add(jet.position);
    camera.quaternion.copy(jet.quaternion);
  } else if (p.view === 2) {
    camera.rotation.set(-Math.PI/2, -p.yaw, 0, 'YXZ');
    camera.position.copy(jet.position);
    camera.position.y += 65;
  } else {
    camera.rotation.set(p.tilt - .105, -p.yaw, -p.bank * .16, 'YXZ');
    camera.position.set(0, 2.7, 27 + p.boost * 3).applyQuaternion(camera.quaternion).add(jet.position);
  }
}

// Two tapered, translucent plumes anchored just inside the rectangular nozzles.
export function burners(jet) {
  const group = new T.Group();
  const geometry = new T.CylinderGeometry(.06, .5, 1, 20, 1, true);
  geometry.translate(0, .5, 0);
  geometry.rotateX(Math.PI/2);
  const mat = new T.ShaderMaterial({
    transparent: true, depthWrite: false, blending: T.AdditiveBlending,
    vertexShader: `
      varying float t, edge;
      void main(){
        vec4 v = modelViewMatrix * vec4(position,1.);
        t = uv.y;
        edge = max(0., dot(normalMatrix * normal, normalize(-v.xyz)));
        gl_Position = projectionMatrix * v;
      }`,
    fragmentShader: `
      varying float t, edge;
      void main(){
        vec3 color = mix(vec3(1.,.47,.19), vec3(.38,.61,1.), t);
        gl_FragColor = vec4(color, .92 * (1.-t) * sqrt(clamp(edge,0.,1.)));
      }`
  });
  for (const x of [-.71, .71]) {
    const plume = new T.Mesh(geometry, mat);
    plume.position.x = x;
    plume.scale.y = .44;
    group.add(plume);
  }
  group.position.set(0,0,6.66);
  group.visible = false;
  jet.add(group);
  return group;
}
