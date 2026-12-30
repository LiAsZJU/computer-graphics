import * as T from 'three';

const { clamp, RAD2DEG: DEG } = T.MathUtils;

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
