import * as T from 'three';

const { clamp, RAD2DEG: DEG, lerp, euclideanModulo: mod } = T.MathUtils;

export function beginRoll(plane, direction) {
  if (plane.roll >= 0) return;
  plane.roll = plane.rollT = 0;
  plane.rollDir = direction;
}

function rollAngle(plane) {
  return plane.roll >= 0 ? plane.rollT * (2 * Math.PI) * plane.rollDir : 0;
}

function axis(value) {
  const magnitude = clamp((Math.abs(value) - .08) / .92, 0, 1);
  return Math.sign(value) * magnitude;
}

function updateRollAndThrottle(plane, dt, boost) {
  if (plane.roll >= 0) {
    plane.rollT += dt * .95;
    plane.roll = plane.rollT;
    if (plane.rollT >= 1) { plane.roll = -1; plane.rollT = 0; }
  }
  plane.boost = lerp(plane.boost, boost ? 1 : 0, 1 - .001 ** dt);
  plane.speed = lerp(plane.speed, 165 + plane.boost * 105, 1 - .05 ** dt);
}

export function launch(matterhorn = false, lakeside = false) {
  const hdg = lakeside ? .89 : Math.PI + (matterhorn ? .79 : .095);
  return {
    x: lakeside ? -13060 : matterhorn ? 4550 : 240,
    z: lakeside ? 9500 : matterhorn ? -3200 : -2750,
    alt: lakeside ? 2080 : matterhorn ? 3450 : 1450,
    range: matterhorn ? 44000 : 7600,
    hdg, bank: 0, bankRate: 0, pitch: 0, pitchRate: 0, roll: -1,
    speed: 165, boost: 0, kts: 430, climb: 0, returning: false,
    yaw: hdg, tilt: 0, view: 0, paused: false,
    aileron: 0, flap: 0, tailPitch: 0, rudder: 0
  };
}

// Exact critically damped response. Keep angular velocity through stick reversals.
function steer(angle, rate, input, limit, frequency, dt) {
  const stick = axis(input);
  const target = limit * stick * (.65 + .35*stick*stick);
  const error = angle - target;
  const impulse = (rate + frequency*error) * dt;
  const decay = Math.exp(-frequency*dt);
  return [target + (error+impulse)*decay, (rate-frequency*impulse)*decay];
}

export function advance(p, dt, horizontal, vertical, boost, elevation) {
  // Bank back towards the valley before the edge of the finite survey.
  if (Math.hypot(p.x, p.z) > p.range) p.returning = true;
  if (p.returning) {
    const error = Math.atan2(-p.x, p.z) - p.hdg;
    const angle = Math.atan2(Math.sin(error), Math.cos(error));
    horizontal = clamp(angle * 2, -1, 1);
    if (Math.abs(angle) < .14) p.returning = false;
  }
  const ktsBefore = p.kts;
  [p.bank, p.bankRate] = steer(p.bank, p.bankRate, horizontal, .56, 5.3, dt);
  [p.pitch, p.pitchRate] = steer(p.pitch, p.pitchRate, -vertical, .26, 6.25, dt);
  updateRollAndThrottle(p, dt, boost);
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
  const pitchTarget = clamp(Math.atan2(p.climb, speed), -.36, .65);
  p.tilt = lerp(p.tilt, pitchTarget, 1 - Math.exp(-8*dt));
  p.yaw = lerp(p.yaw, p.hdg, 1 - Math.exp(-8*dt));
  p.heading = Math.round(mod(p.hdg * DEG, 360)) % 360;

  // Visual control mixing in degrees. Trim settles as the airspeed stabilizes.
  const response = 1 - Math.exp(-10*dt);
  const acceleration = dt ? (p.kts-ktsBefore)/dt : 0;
  const trim = -.0035*acceleration - .0015*(p.kts-430);
  const pitch = (pitchTarget-p.tilt)*85 + 8*p.tilt + 3*p.bank*p.bank;
  const roll = p.roll >= 0 ? 24*p.rollDir : (p.bankRate*6.5 + 2*p.bank)*430/p.kts;
  p.aileron = lerp(p.aileron, clamp(roll,-24,24), response);
  p.flap = lerp(p.flap, clamp(.48*pitch + 3*p.bank*p.bank,-3,8), response);
  p.tailPitch = lerp(p.tailPitch, clamp(.8*pitch+trim,-12,12), response);
  p.rudder = lerp(p.rudder, clamp(p.bankRate*3 + 8*p.bank*430/p.kts,-14,14), response);
}

export function controlSurfaces(jet) {
  // Each swept hinge is stored in the model's local coordinates.
  function hinge(name) {
    const mesh = jet.getObjectByName(name);
    const axis = new T.Vector3().fromArray(mesh.userData.hinge).normalize();
    return angle => mesh.quaternion.setFromAxisAngle(axis,angle/DEG);
  }
  const aileronL = hinge('AileronL'), aileronR = hinge('AileronR');
  const flapL = hinge('FlaperonL'), flapR = hinge('FlaperonR');
  const rudderL = hinge('RudderL'), rudderR = hinge('RudderR');
  const left = jet.getObjectByName('StabilatorL'), right = jet.getObjectByName('StabilatorR');
  return ({aileron = 0, flap = 0, tailPitch = 0, rudder = 0} = {}) => {
    // Positive roll raises the right trailing edges. Both flaperons also carry lift.
    aileronL(aileron);
    aileronR(-aileron);
    flapL(1.15 * (flap + .65*aileron));
    flapR(1.15 * (flap - .65*aileron));
    const tailRoll = .4*aileron;
    left.rotation.x = clamp(-tailPitch+tailRoll,-24,24)/DEG;
    right.rotation.x = clamp(-tailPitch-tailRoll,-24,24)/DEG;
    rudderL(rudder);
    rudderR(rudder);
  };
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

// One local volume for both exhausts. Only the area behind the jet is refracted.
export function burners(jet) {
  const backdrop = new T.FramebufferTexture(512, 512);
  backdrop.minFilter = backdrop.magFilter = T.LinearFilter;
  const origin = new T.Vector2(), center = new T.Vector3();
  const noise = new T.DataTexture(Uint8Array.from({length:128*128},
    () => Math.random()*256),128,128,T.RedFormat);
  noise.wrapS = noise.wrapT = T.RepeatWrapping;
  noise.minFilter = noise.magFilter = T.LinearFilter;
  noise.needsUpdate = true;
  const power = { value: 0 }, time = { value: 0 };
  // The two nozzles share one material. Keep the glow behind the metal lip.
  const heat = { value: 0 };
  jet.getObjectByName('NozzleL').material.onBeforeCompile = shader => {
    shader.uniforms.heat = heat;
    shader.vertexShader = 'varying vec3 duct;\n' + shader.vertexShader.replace(
      '#include <begin_vertex>', '#include <begin_vertex>\n duct = position;');
    shader.fragmentShader = 'varying vec3 duct; uniform float heat;\n' + shader.fragmentShader.replace(
      '#include <emissivemap_fragment>', `
        #include <emissivemap_fragment>
        float radius = length(duct.xy);
        float liner = 1. - smoothstep(.40,.53,radius);
        float band = .54+.16*cos((radius-.155)*50.)+.14*sin(16.*atan(duct.y,duct.x)+radius*13.);
        vec3 hot = vec3(1.,.17,.025)*band+vec3(1.,.56,.18)*heat*heat*.29;
        totalEmissiveRadiance += hot * heat * liner * smoothstep(6.1,6.16,duct.z);
      `).replace('#include <opaque_fragment>', `
        outgoingLight *= 1.-.75*liner*(1.-smoothstep(6.42,7.10,duct.z))/(1.+heat*4.);
        #include <opaque_fragment>
      `);
  };
  const material = new T.ShaderMaterial({
    transparent: true, depthWrite: false,
    uniforms: { time, power, noiseMap:{value:noise}, backdrop:{value:backdrop}, origin:{value:origin} },
    vertexShader: `
      varying vec3 entry, direction;
      void main(){
        vec4 v = modelViewMatrix * vec4(position, 1.);
        entry = position;
        direction = v.xyz * mat3(modelViewMatrix);
        gl_Position = projectionMatrix * v;
      }`,
    fragmentShader: `
      varying vec3 entry, direction;
      uniform float time, power;
      uniform vec2 origin;
      uniform sampler2D noiseMap, backdrop;
      void main(){
        vec3 ray = normalize(direction);
        vec3 extent = vec3(1.7,.88,4.7);
        vec3 span = abs(extent*sign(ray)-entry)/max(abs(ray),vec3(.00001));
        float stepSize = min(span.x,min(span.y,span.z)) / 40.;
        vec3 p = entry + ray*(.5*stepSize);
        p.z += 3.46;
        vec3 energy = vec3(0.);
        float density = 0.;
        vec2 warp = vec2(0.);
        for (int i=0; i<40; ++i, p+=ray*stepSize) {
          float x = abs(p.x)-.73;
          float z = max(0.,p.z);
          float clock = time + sign(p.x)*2.8;
          if (p.z < 0.) continue;
          float pulse = sin(clock*30.)*.032 + sin(clock*51.)*.016;
          float t = z/(.48 + power*(7.6+pulse*5.));
          vec2 uv = vec2(x*8.+p.y*3.,z*3.-clock*14.);
          vec2 eddy = vec2(texture2D(noiseMap,uv/128.).r,
            texture2D(noiseMap,(uv*3.4+vec2(p.y*27.,clock*9.))/128.).r)-.5;
          float turbulence = eddy.x + eddy.y*.58;
          float haze = exp(-4.*dot(vec2(x,p.y),vec2(x,p.y)))*(1.-smoothstep(2.,8.4,z));
          warp += eddy*haze*smoothstep(.25,1.7,z);
          if (t>=1.) continue;
          float cell = z*(3.58+.19*z)+.64*turbulence;
          float wave = cos(cell);
          float width = mix(.51,.32,smoothstep(.0,.64,t));
          width *= 1.+(.42*turbulence*t-.17*wave)*smoothstep(0.,.76,z);
          float r = length(vec2(x,p.y)+eddy*(.016+.21*t))/width;
          float core = exp(-3.8*r*r);
          float gas = exp(-1.66*r*r);
          float shock = smoothstep(.34,1.,cos(cell-1.9*r))*(1.-t);
          vec3 flame = vec3(1.,.31,.065)*gas*(.59+shock);
          flame += vec3(1.,.69,.41)*core*(.38+3.6*shock);
          flame += vec3(.065,.084,.22)*exp(-4.*(r-.86)*(r-.86));
          float fade = (1.-smoothstep(.08,1.,t))*exp(-.85*t)*power;
          energy += flame * fade * (1.+turbulence*1.15+pulse);
          density += gas * fade;
        }
        vec2 pixel = gl_FragCoord.xy-origin;
        vec2 delta = warp*stepSize*(2.2+power*4.5);
        vec3 behind = texture2D(backdrop,(pixel+delta)/512.).rgb;
        vec3 glow = 1.-exp(-energy*stepSize*mix(1.65,1.,abs(ray.z)));
        behind *= exp(-density*stepSize*.55);
        float margin = max(abs(pixel.x-256.),abs(pixel.y-256.));
        gl_FragColor = vec4(behind+(1.-behind)*glow,1.-smoothstep(245.,255.,margin));
      }`
  });
  const exhaust = new T.Mesh(new T.BoxGeometry(3.4,1.76,9.4),material);
  exhaust.position.z = 10.59;
  exhaust.visible = false;
  exhaust.onBeforeRender = (renderer, scene, camera) => {
    center.setFromMatrixPosition(exhaust.matrixWorld).project(camera);
    const {width, height} = renderer.domElement;
    origin.set(Math.round((center.x+1)*width*.5)-256,Math.round((center.y+1)*height*.5)-256);
    renderer.copyFramebufferToTexture(backdrop,origin);
  };
  jet.add(exhaust);
  return (plane, dt) => {
    exhaust.visible = !!plane && plane.view !== 1;
    power.value = plane?.boost ?? 0;
    time.value += dt;
    heat.value = plane ? (.19+power.value*1.58)*(1.+.034*Math.sin(time.value*38)) : 0;
  };
}
