import * as T from 'three';

// LV95, +X east, +Z south. Origins: Lauterbrunnen 2636000/1158000, Matterhorn 2617000/1092000.
const sun = new T.Vector3(.602, .764, .233).normalize();

export function landscape(scene, heights, { aerial, light, rock, sky, cliff, meadow, relief, valleyDetail, groves, region }, center) {
  // Align the brightest point of Qwantani Noon with the baked shadow direction.
  const turn = (1229.5 / 2048 - .5) * Math.PI * 2 - Math.atan2(sun.z, sun.x);
  const key = new T.DirectionalLight(0xfff4df, 4.25);
  const bounce = new T.HemisphereLight(0xc6dfff, 0xe6d9be, .85);
  function positionSun(position) {
    key.target.position.copy(position);
    key.position.copy(position).addScaledVector(sun, 25);
    // Sample the terrain towards the sun. Soften the transition across a ridge.
    let clearance = 100;
    for (let t=15; t<4200; t*=1.13) {
      const h = elevation(position.x + sun.x*t, position.z + sun.z*t);
      clearance = Math.min(clearance, position.y + sun.y*t - h);
    }
    const direct = T.MathUtils.smoothstep(clearance, -15, 15);
    key.intensity = 4.25 * direct;
    bounce.intensity = .46 + .44 * direct;
  }
  key.castShadow = true;
  key.shadow.mapSize.set(1024,1024);
  Object.assign(key.shadow.camera, {left:-11,right:11,top:11,bottom:-11,near:8,far:42});
  key.shadow.normalBias = .014;
  key.shadow.bias = -.0002;
  scene.add(key.target);
  scene.add(key, bounce);
  const treeShade = region && new T.DataTexture(new Uint8Array(1024*1024),1024,1024,T.RedFormat);
  if (treeShade) {
    treeShade.magFilter = treeShade.minFilter = T.LinearFilter;
    treeShade.needsUpdate = true;
  }
  const uniforms = {
    treeShade: { value: treeShade }, shadeOrigin: { value: treeShade?.offset },
    sun: { value: sun }, sky: { value: sky }, turn: { value: turn },
    aerial: { value: aerial }, lightMap: { value: light }, rock: { value: rock },
    cliffMap: { value: cliff }, meadow: { value: meadow }, relief: { value: relief },
    valleyDetail: { value: valleyDetail }, groves: { value: groves },
    clock: { value: 0 }, region: { value: region }, mapWidth: { value: region ? 100000 : 38400 },
    aircraftShadow: { value: null }, sunMatrix: { value: key.shadow.matrix }
  };
  const common = `
    uniform vec3 sun;
    varying vec3 pos;
    vec3 atmosphere(vec3 ray) {
      float facing = max(0., dot(sun, ray));
      return mix(vec3(.55,.83,1.27), vec3(1.03,1.32,1.65), facing*facing);
    }`;
  const finish = `
    #include <tonemapping_fragment>
    #include <colorspace_fragment>
  `;
  const backdrop = new T.Mesh(new T.SphereGeometry(32000, 48, 32), new T.ShaderMaterial({
    side: T.BackSide, depthWrite: false, uniforms,
    vertexShader: `varying vec3 pos;
      void main(){pos=position; gl_Position=projectionMatrix*vec4(mat3(viewMatrix)*position,1.); }`,
    fragmentShader: common + `
      uniform sampler2D sky;
      uniform float turn;
      void main() {
        vec3 d = normalize(pos);
        float e = asin(d.y);
        vec2 uv = vec2(fract(.5+(atan(d.z,d.x)+turn)/6.2831853), .5+e/3.14159);
        vec3 c = texture2D(sky,uv).rgb * vec3(1.35,2.08,3.05);
        c = mix(atmosphere(d), c, smoothstep(.0,.15,e));
        #ifndef TONE_MAPPING
          // Desaturate the reflected sky and keep the sun in the direct light.
          c = min(mix(vec3(dot(c, vec3(.2126,.7152,.0722))), c, .36), vec3(4.));
        #endif
        gl_FragColor = vec4(c,1.);
        ${finish}
      }`
  }));
  backdrop.renderOrder = 10;
  scene.add(backdrop);

  for (const map of [rock, cliff, meadow]) {
    map.wrapS = map.wrapT = T.RepeatWrapping;
    map.anisotropy = 4;
  }
  aerial.anisotropy = 4;
  const material = new T.ShaderMaterial({
    defines: region ? { MATTERHORN: 1 } : {},
    uniforms, side: T.FrontSide,
    vertexShader: `varying vec3 pos;
      varying vec3 terrainNormal;
      void main(){
        pos=position;
        terrainNormal=normal;
        gl_Position=projectionMatrix*viewMatrix*vec4(position,1.);
      }`,
    fragmentShader: common + `
      varying vec3 terrainNormal;
      uniform sampler2D aerial, valleyDetail, lightMap, rock, cliffMap, meadow, relief;
      uniform sampler2D aircraftShadow, groves, region, treeShade;
      uniform vec2 shadeOrigin;
      uniform float mapWidth, clock;
      uniform mat4 sunMatrix;
      #ifdef MATTERHORN
      // Trace the reflected ray against the low-resolution height in the cover atlas.
      vec3 lakeColor(vec2 uv, vec3 ray, float depth, float sunlit) {
        vec2 p = pos.xz;
        vec2 ripples = vec2(texture2D(meadow,p/152.+clock*vec2(.002,.005)).g,
                            texture2D(meadow,p.yx/67.-clock*vec2(.003,.008)).g)-.5;
        vec3 n = normalize(vec3(ripples.x*.145,1.,ripples.y*.115));
        vec3 r = reflect(ray,n);
        vec3 reflection = atmosphere(r);
        float t = 50.;
        for (int i=0; i<17; i++) {
          vec2 sampleUV = uv + r.xz*vec2(1.,-1.)*t/mapWidth;
          float terrain = textureLod(groves,sampleUV,0.).a*5100.-300.;
          float hit = terrain-pos.y-max(.025,r.y)*t;
          if (hit>12.) {
            vec3 ridge = textureLod(region,sampleUV,1.).rgb;
            float light = textureLod(lightMap,sampleUV,1.).r;
            reflection = mix(ridge*ridge*(.29+light),reflection,.065+t*.000039);
            break;
          }
          t *= 1.36;
        }
        float fresnel = .034+.83*pow(1.-clamp(-dot(ray,n),0.,1.),5.);
        vec3 water = mix(vec3(.052,.30,.265),vec3(.009,.102,.132),depth);
        water *= .52+.51*sunlit+ripples.x*.24;
        float glint = pow(max(0.,dot(r,sun)),650.)*sunlit;
        return mix(water,reflection,fresnel)+vec3(2.7,2.4,2.)*glint;
      }
      #endif
      // Side projections avoid stretching the orthophoto across steep slopes.
      float stone(vec3 p, float weightX) {
        return mix(texture2D(cliffMap,p.xy).g,texture2D(cliffMap,p.zy).g,weightX);
      }
      void main(){
        vec3 ray = normalize(pos-cameraPosition);
        float dist = distance(cameraPosition,pos);
        vec2 q = pos.xz * vec2(1.,-1.);
        vec2 mapUV = .5+q/mapWidth;
        vec3 illumination = texture2D(lightMap,mapUV).rgb;
        vec2 uv = .5+q/vec2(10000.,12000.);
        vec4 ortho = texture2D(aerial,uv);
        vec3 photo = ortho.rgb;
        #ifdef MATTERHORN
          vec2 local = q/4000.;
          float closeUp = 1.-smoothstep(1400.,5700.,dist);
        #else
          vec2 local = q/vec2(4000.,8000.);
          float closeUp = 1.-smoothstep(700.,3100.,dist);
        #endif
        float coverage = 1.-smoothstep(.42,.497,max(abs(local.x),abs(local.y)));
        vec3 localPhoto = texture2D(valleyDetail,.5+local).rgb;
        #ifndef MATTERHORN
        float woods = (1.-texture2D(groves,.5+local,2.).r)*coverage;
        // Suppress baked-in crown highlights where the 3D trees cast shade.
        localPhoto = mix(localPhoto,vec3(.188,.217,.17),woods*.84);
        #endif
        photo = mix(photo,localPhoto,coverage*closeUp);
        vec3 detail = texture2D(rock,(q + pos.y * vec2(.44,.68))/520.).rgb;
        float cliff = 1.-smoothstep(.46,.82,terrainNormal.y);
        #ifdef MATTERHORN
        // Blend Swiss orthophotos into the regional mosaic at the survey boundary.
        vec2 bed = q + pos.y * vec2(.36,.59);
        float strata = texture2D(meadow,bed/1200.).g-.5;
        vec3 satellite = texture2D(region,mapUV+strata*vec2(.00042,.00027)).rgb;
        satellite = mix(satellite,vec3(dot(satellite,vec3(.24,.64,.12))),.29);
        float ledge = smoothstep(.16,.71,cliff+strata*.62);
        satellite = mix(satellite,vec3(.37,.35,.345),ledge*.77);
        satellite *= .94+clamp(strata*1.19,-.45,.4);
        vec3 base = mix(satellite*vec3(.81,.85,.91),photo,ortho.a);
        // Cover channels are surface water, grassland, trees and ground height.
        vec3 cover = texture2D(groves,mapUV).rgb;
        float woods = cover.b*(1.-smoothstep(2120.,2390.,pos.y))*(1.-cliff);
        float turf = cover.g*(1.-smoothstep(2550.,2990.,pos.y))*(1.-cliff);
        vec3 pasture = mix(vec3(.32,.39,.22),vec3(.55,.51,.31),smoothstep(1550.,2620.,pos.y));
        base = mix(base,pasture*(.74+detail.g*.52+strata),turf*.71);
        base = mix(base,vec3(.165,.244,.162)*(.61+detail.r+strata*1.25),woods*.86);
        float ice = smoothstep(.48,.87,base.b)*smoothstep(2200.,2850.,pos.y);
        float snow = smoothstep(3030.,3870.,pos.y+detail.r*340.-cliff*810.);
        base = mix(base,vec3(.82,.88,.93),max(ice*.23,snow*.48));
        base = base*(.85+detail*.19) + vec3(.042,.056,.073);
        #else
        float snow = smoothstep(2460.,2920.,pos.y+detail.r*430.-illumination.r*400.);
        vec3 alpine = mix(vec3(.13,.20,.145),vec3(.39,.36,.37),smoothstep(1300.,2100.,pos.y));
        alpine = mix(alpine,vec3(.91,.91,.96),snow) * (.46+detail * 1.08);
        photo = mix(photo, detail * (.52 + photo.g), cliff*.53);
        float border = max(abs(uv.x-.5),abs(uv.y-.5));
        vec3 base = mix(alpine,photo*(.85+detail*.27),1.-smoothstep(.38,.499,border));
        #endif
        float reliefLight = 0.;
        float canopy = 0.;
        float grain = 0.;
        if (closeUp > 0.) {
          vec3 n = terrainNormal * terrainNormal;
          float weightX = n.x / max(.0001,n.x+n.z);
          vec3 outcrop = pos + (detail-.4)*34.;
          float crags = stone(outcrop / vec3(143.,94.,143.),weightX) - .49;
          float cracks = stone(pos.zyx / vec3(33.,27.,33.),1.-weightX) - .49;
          float mask = 1.-smoothstep(3780.,4090.,max(abs(q.x),abs(q.y)));
          reliefLight = (texture2D(relief,.5+q/8192.).r - .502)*mask*closeUp;
          #ifdef MATTERHORN
          float debris = texture2D(meadow,vec2(bed.y,-bed.x)/376.+.17).g-.5;
          float vegetation = texture2D(rock,q/70.).g-.42;
          float contact = texture2D(treeShade,.5+(pos.xz-shadeOrigin)/4096.).r;
          contact *= 1.-smoothstep(1050.,1830.,dist);
          canopy = woods*.26*closeUp+contact*.93;
          base *= 1.-contact*.24;
          debris += vegetation*(turf+woods*1.64);
          float stoneGrain = crags*1.2+cracks*.68;
          grain = mix(debris*.83,stoneGrain,cliff)*(1.-ice*.48)*closeUp;
          #else
          vec3 limestone = vec3(.445,.434,.423) * (.68 + .75*base.g);
          base = mix(base,limestone,closeUp*cliff*.70);
          float grass = texture2D(meadow,q/61.).g - .38;
          float scree = texture2D(rock,(q+pos.y*.39)/83.).g - .39;
          grain = mix(grass*1.40+scree*.42,crags*1.38+cracks*.81,cliff)*closeUp;
          canopy = (1.-texture2D(groves,.5+local).r)*coverage*(1.-smoothstep(850.,2100.,dist));
          #endif
          base *= 1.+clamp(grain,-.49,.49);
        }
        // Recover small rock and turf slopes from the same projected detail.
        vec3 N = normalize(terrainNormal);
        vec3 dx = dFdx(pos), dy = dFdy(pos);
        vec3 r1 = cross(dy,N), r2 = cross(N,dx);
        float det = dot(dx,r1);
        vec3 gradient = (dFdx(grain)*r1 + dFdy(grain)*r2)*sign(det)/max(abs(det),.0001);
        vec3 normal = normalize(N - gradient*mix(.17,1.55,cliff));
        float slope = max(0.,illumination.r*2.-1.+reliefLight*.89+dot(normal-N,sun));
        float sunlit = illumination.g*(.14+.86*sqrt(slope));
        sunlit *= 1.-.76*canopy;
        // Project the existing jet shadow beyond its short self-shadow frustum.
        vec3 lightPos = (sunMatrix * vec4(pos,1.)).xyz;
        if (lightPos.z > 1. && lightPos.z < 16. && all(lessThan(abs(lightPos.xy-.5),vec2(.5)))) {
          float shadow = 0.;
          for (int i=0; i<8; ++i) {
            float a = float(i)*2.4;
            vec2 offset = vec2(cos(a),sin(a))*sqrt(float(i))*.0024*lightPos.z;
            shadow += 1.-step(.99, texture2D(aircraftShadow,lightPos.xy+offset).r);
          }
          sunlit *= 1.-shadow*.106*(1.-smoothstep(6.,16.,lightPos.z));
        }
        vec3 fill = mix(vec3(.42,.44,.45),vec3(.34,.49,.76),max(N.y,0.))*(.42+.68*illumination.b);
        vec3 c = pow(max(base,vec3(.01)),vec3(1.65)) * (fill + vec3(1.40,1.31,1.15)*sunlit);
        c += vec3(.058,.053,.047)*cliff*sunlit*pow(max(0.,dot(normal,normalize(sun-ray))),12.);
        c *= 1.+reliefLight*.88;
        #ifdef MATTERHORN
        float lake = smoothstep(.28,.66,cover.r+strata*.14);
        // Small patches of standing water only on gently sloping, exposed ground.
        float flatGround = smoothstep(.994,.9996,N.y)*(1.-clamp(woods+ice,0.,1.));
        float puddle = flatGround*closeUp*smoothstep(.125,.24,strata+.32*(detail.g-.45));
        float wet = max(lake,puddle);
        if (wet>.01) {
          float depth = smoothstep(.55,1.,cover.r);
          vec3 water = lakeColor(mapUV,ray,depth,sunlit);
          c = mix(c,water,max(lake,puddle*.68));
        }
        #endif
        float density = .000046 + .000038 * exp(-max(0.,pos.y-900.)/740.);
        float haze = 1.-exp(-dist*density);
        haze = mix(haze,1.,smoothstep(12400.,18400.,dist));
        #ifdef MATTERHORN
        haze = max(haze,smoothstep(46400.,49900.,max(abs(q.x),abs(q.y))));
        #endif
        c = mix(c,atmosphere(ray),haze*haze*(1.7-.7*haze));
        gl_FragColor=vec4(c,1.);
        ${finish}
      }`
  });

  // The central 5 m mesh switches to half resolution outside the near field.
  const size = Math.sqrt(heights.length);
  const axis = Float32Array.from({ length: size }, (_, i) => {
    if (region) {
      const k = Math.abs(i-1248);
      return Math.sign(i-1248)*(5*k + 43760*(Math.max(0,k-288)/960)**2);
    }
    const t = 2*i/(size-1)-1;
    return 3840*t + 15360*t**5;
  });
  const n = 96;
  const fine = new T.PlaneGeometry(1, 1, n, n).index;
  const coarse = [], stride = n+1, patches = [];
  // Keep the same edge vertices on both levels so adjacent tiles cannot split.
  for (let z=0; z<n; z+=2) {
    for (let x=0; x<n; x+=2) {
      const a=z*stride+x, b=a+2*stride, c=b+2, d=a+2;
      const middle=a+stride+1;
      if (x && z && x<n-2 && z<n-2) {
        coarse.push(a,b,d,b,c,d);
        continue;
      }
      const ring=[a];
      if (!x) ring.push(a+stride);
      ring.push(b);
      if (z===n-2) ring.push(b+1);
      ring.push(c);
      if (x===n-2) ring.push(d+stride);
      ring.push(d);
      if (!z) ring.push(a+1);
      for (let i=0;i<ring.length;i++) coarse.push(middle,ring[i],ring[(i+1)%ring.length]);
    }
  }
  const far = new T.Uint16BufferAttribute(coarse,1);
  function updateDetail(position, time = 0) {
    uniforms.clock.value = time;
    uniforms.aircraftShadow.value = key.shadow.map?.texture;
    for (const tile of patches) {
      const distance = tile.geometry.boundingBox.distanceToPoint(position);
      tile.visible = distance < 18500;
      tile.geometry.setIndex(distance < 2100 ? fine : far);
    }
  }
  for (let row = 0; row < size-1; row += n) {
    for (let col = 0; col < size-1; col += n) {
      const positions = new Float32Array((n+1)**2 * 3);
      const normals = new Int8Array(positions.length);
      let k = 0;
      for (let j = row; j <= row+n; j++) {
        for (let i = col; i <= col+n; i++) {
          const l = Math.max(i-1,0), r = Math.min(i+1,size-1);
          const u = Math.max(j-1,0), d = Math.min(j+1,size-1);
          const dx = (heights[j*size+r]-heights[j*size+l])/(8*(axis[r]-axis[l]));
          const dz = (heights[d*size+i]-heights[u*size+i])/(8*(axis[d]-axis[u]));
          const scale = 127/Math.sqrt(1+dx*dx+dz*dz);
          normals[k] = -dx*scale;
          normals[k+1] = scale;
          normals[k+2] = -dz*scale;
          positions[k++] = axis[i];
          positions[k++] = heights[j*size+i] / 8;
          positions[k++] = axis[j];
        }
      }
      const geo = new T.BufferGeometry();
      geo.setAttribute('position', new T.BufferAttribute(positions,3));
      geo.setAttribute('normal', new T.BufferAttribute(normals,3,true));
      geo.setIndex(far);
      geo.computeBoundingBox();
      geo.computeBoundingSphere();
      const tile = new T.Mesh(geo, material);
      patches.push(tile);
      scene.add(tile);
    }
  }

  // Use the same nonuniform grid and triangle diagonal as the visible mesh.
  function cell(value) {
    let low = 0, high = size - 1;
    while (low + 1 < high) {
      const mid = (low + high) >> 1;
      if (axis[mid] <= value) low = mid;
      else high = mid;
    }
    return low;
  }
  function elevation(x, z) {
    const i = cell(x), j = cell(z), k = j * size + i;
    const u = (x - axis[i]) / (axis[i+1] - axis[i]);
    const v = (z - axis[j]) / (axis[j+1] - axis[j]);
    const b = heights[k+1], c = heights[k+size];
    return (u + v <= 1
      ? heights[k] * (1-u-v) + b*u + c*v
      : heights[k+size+1] * (u+v-1) + b*(1-v) + c*(1-u)) / 8;
  }
  positionSun(center);
  updateDetail(center);
  return { elevation, positionSun, updateDetail, treeShade };
}

// Both maps share the same crossed spruce planes and canopy atlas.
export function forest(scene, trees, spruce, light, groves, elevation, treeShade) {
  const geo = new T.InstancedBufferGeometry();
  geo.setAttribute('position',new T.Float32BufferAttribute([
    -1,0,0, 1,0,0, 1,1,0, -1,1,0, 0,0,-1, 0,0,1, 0,1,1, 0,1,-1
  ],3));
  geo.setIndex([0,1,2,0,2,3,4,5,6,4,6,7]);
  const instances = new T.InstancedBufferAttribute(trees || new Float32Array(320*320*4),4);
  geo.setAttribute('tree',instances);
  const material = new T.ShaderMaterial({
    defines: trees ? {} : { MATTERHORN: 1 },
    side: T.DoubleSide, alphaToCoverage: true,
    uniforms: { spruce:{value:spruce}, lightMap:{value:light}, sun:{value:sun} },
    vertexShader: `
      attribute vec4 tree;
      uniform sampler2D lightMap;
      uniform vec3 sun;
      varying vec2 tex;
      varying vec3 tint;
      void main() {
        #ifdef MATTERHORN
        vec3 base = tree.xyz;
        const float widthMeters = 100000.;
        #else
        vec3 base = tree.xyz / vec3(16.,16.,8.) - vec3(2048.,0.,4096.);
        const float widthMeters = 38400.;
        #endif
        float dist = distance(base,cameraPosition);
        if (dist > 2100.) { gl_Position = vec4(2.,2.,2.,1.); return; }
        float seed = fract(tree.w*.618);
        float h = tree.w/256. * (1.-smoothstep(1050.,2100.,dist));
        float a = seed*3.14159;
        vec2 across = mat2(cos(a),sin(a),-sin(a),cos(a))*position.xz;
        float width = .27+.115*fract(tree.w*.129);
        vec3 pos = base+vec3(across.x*width,position.y-.09,across.y*width)*h;
        vec3 lit = texture2D(lightMap,.5+base.xz*vec2(1.,-1.)/widthMeters).rgb;
        float direct = lit.g * lit.r * (1.+1.31*dot(across,sun.xz));
        tint = (vec3(.035,.052,.069)+vec3(.219,.241,.175)*direct)
          * (.44+fract(tree.w*.337)*.81) * (.12+position.y*1.24);
        tint += vec3(.012,.017,.025)*smoothstep(260.,2100.,dist);
        float u = .5+.5*(position.x+position.z);
        tex = vec2((floor(seed*4.)+u)*.25,position.y);
        gl_Position = projectionMatrix*viewMatrix*vec4(pos,1.);
      }`,
    fragmentShader: `
      uniform sampler2D spruce;
      varying vec2 tex;
      varying vec3 tint;
      void main(){
        vec4 leaf = texture2D(spruce,tex);
        float opacity = smoothstep(.26,.76,leaf.a);
        if (opacity < .01) discard;
        gl_FragColor = vec4(leaf.rgb*tint,opacity);
        #include <tonemapping_fragment>
        #include <colorspace_fragment>
      }`
  });
  const mesh = new T.Mesh(geo,material);
  mesh.frustumCulled = false;
  scene.add(mesh);
  if (trees) return;

  // Move a 4.48 km window through the forest. Each cell keeps its seed when revisited.
  const canvas = document.createElement('canvas');
  canvas.width = canvas.height = 2048;
  const ctx = canvas.getContext('2d');
  ctx.drawImage(groves.image,0,0,2048,2048);
  const density = ctx.getImageData(0,0,2048,2048).data;
  let lastX, lastZ;
  return position => {
    const cx = Math.round(position.x/280)*20, cz = Math.round(position.z/280)*20;
    if (cx === lastX && cz === lastZ) return;
    lastX = cx;
    lastZ = cz;
    // A 4 m per texel ground shadow, updated only when the tree window moves.
    treeShade.offset.set(cx*14,cz*14);
    const shade = treeShade.image.data;
    shade.fill(0);
    let count = 0;
    for (let j=cz-160; j<cz+160; j++) {
      for (let i=cx-160; i<cx+160; i++) {
        const hash = Math.imul(Math.imul(i,73856093)^Math.imul(j,19349663),1597334677) >>> 0;
        const x = i*14 + (hash & 255)*.051, z = j*14 + ((hash>>8)&255)*.051;
        const k = 4*(Math.floor(1024+z*.02048)*2048+Math.floor(1024+x*.02048));
        if (density[k] > 15 || density[k+2] <= (hash>>>24)) continue;
        const y = elevation(x,z);
        if (y > 2330) continue;
        const height = (11+((hash>>16)&255)*.052)*(1-.65*T.MathUtils.smoothstep(y,1930,2330));
        instances.setXYZW(count++,x,y,z,Math.round(height*256));
        const u = 512+(x-cx*14)/4, v = 512+(z-cz*14)/4;
        if (u<7 || u>1017 || v<5 || v>1019) continue;
        for (let step=0; step<4; step++) {
          const a = u-height*.055*step, b = v-height*.021*step;
          for (let row=Math.floor(b)-1; row<=Math.ceil(b)+1; row++) {
            for (let col=Math.floor(a)-1; col<=Math.ceil(a)+1; col++) {
              const d = (row-b)**2+(col-a)**2;
              const index = row*1024+col;
              shade[index] = Math.max(shade[index],240-25*step-d*81);
            }
          }
        }
      }
    }
    treeShade.needsUpdate = true;
    geo.instanceCount = count;
    instances.clearUpdateRanges();
    instances.addUpdateRange(0,count*4);
    instances.needsUpdate = true;
    mesh.visible = count > 0;
  };
}
