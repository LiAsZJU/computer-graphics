import { advance, beginRoll, burners, follow, launch, controlSurfaces } from './flight.js';
import * as T from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { HDRLoader } from 'three/addons/loaders/HDRLoader.js';
import { landscape, forest } from './terrain.js';

const $ = selector => document.querySelector(selector);
async function preview() {
  const map = new URLSearchParams(location.search).get('map');
  const lakeside = map === 'placemoulin';
  const matterhorn = map !== 'lauterbrunnen';
  $('#map').value = lakeside ? 'placemoulin' : matterhorn ? 'matterhorn' : 'lauterbrunnen';
  $('#map').onchange = e => {
    location.href = e.target.value === 'matterhorn' ? location.pathname : '?map=' + e.target.value;
  };
  const title = lakeside ? '普拉斯穆兰湖' : matterhorn ? '马特洪峰' : '劳特布龙嫩';
  document.title = '天际线 SKYLINE · ' + title;
  $('#loading').textContent = '正在加载' + title + '…';
  const terrain = matterhorn ? 'assets/matterhorn/' : 'assets/';
  const canvas = $('canvas');
  const renderer = new T.WebGLRenderer({ canvas, antialias:true });
  renderer.toneMapping = T.ACESFilmicToneMapping;
  renderer.toneMappingExposure = .92;
  const scene = new T.Scene();
  const camera = new T.PerspectiveCamera(42, 1, .4, 40000);
  const controls = new OrbitControls(camera, canvas);
  controls.enablePan = false;
  controls.enableDamping = true;
  controls.dampingFactor = .14;
  controls.minDistance = 12;
  controls.maxDistance = 115;
  controls.autoRotateSpeed = 1.3;
  if (lakeside) controls.target.set(-12620, 2170, 9060);
  else if (matterhorn) controls.target.set(2740, 3880, -2150);
  else controls.target.set(120, 2690, -510);
  const previewYaw = lakeside ? -.32 : matterhorn ? -1.78 : -1.10;
  const texture = new T.TextureLoader();
  const [height, valley, light, rock, sky, model, cliff, meadow, relief, valleyDetail,
    trees, spruce, groves, region] = await Promise.all([
    fetch(terrain + 'alps.bin').then(r => r.arrayBuffer()),
    texture.loadAsync(terrain + 'valley.webp'), texture.loadAsync(terrain + 'light.webp'),
    texture.loadAsync('assets/rock.jpg'), new HDRLoader().loadAsync('assets/noon.hdr'),
    new GLTFLoader().loadAsync('assets/f22a.glb'),
    texture.loadAsync('assets/marble_cliff_03.jpg'),
    texture.loadAsync(matterhorn ? terrain + 'scree.webp' : 'assets/aerial_grass_rock.jpg'),
    texture.loadAsync(terrain + 'relief.webp'), texture.loadAsync(terrain + 'valley-detail.webp'),
    !matterhorn && fetch('assets/forest.bin').then(r => r.arrayBuffer()),
    texture.loadAsync('assets/spruce.webp'),
    texture.loadAsync(matterhorn ? terrain + 'cover.webp' : 'assets/groves.webp'),
    matterhorn && texture.loadAsync(terrain + 'region.webp')
  ]);
  valleyDetail.anisotropy = 4;
  const { elevation, positionSun, updateDetail, treeShade } = landscape(scene, new Uint16Array(height),
    { aerial: valley, light, rock, sky, cliff, meadow, relief, valleyDetail, groves, region }, controls.target);
  // Capture the valley before adding the aircraft, once for all viewing angles.
  const reflections = new T.PMREMGenerator(renderer);
  scene.environment = reflections.fromScene(scene, 0, 1, camera.far, {position: controls.target}).texture;
  scene.environmentIntensity = 1.12;
  reflections.dispose();
  const updateForest = forest(scene, trees && new Uint16Array(trees), spruce, light, groves, elevation, treeShade);
  const jet = model.scene;
  // The panel atlas packs seam depth, roughness and metalness into RGB.
  const paint = jet.getObjectByName('F-22A').material;
  paint.bumpMap = paint.roughnessMap;
  paint.bumpMap.anisotropy = 8;
  paint.bumpScale = .26;
  paint.onBeforeCompile = shader => {
    shader.fragmentShader = shader.fragmentShader.replace('#include <map_fragment>', `
      #include <map_fragment>
      float gray = diffuseColor.g;
      float paint = smoothstep(.026,.055,gray) * (1.-smoothstep(.12,.245,gray));
      diffuseColor.rgb = mix(diffuseColor.rgb, vec3(.145,.157,.169), paint);
    `).replace('#include <roughnessmap_fragment>', `
      #include <roughnessmap_fragment>
      diffuseColor.rgb *= .24 + 1.13 * texelRoughness.r;
    `);
  };
  const glass = jet.getObjectByName('Canopy').material;
  glass.envMap = scene.environment;
  glass.envMapIntensity = 1.65;
  glass.onBeforeCompile = shader => {
    shader.fragmentShader = shader.fragmentShader.replace('#include <opaque_fragment>', `
      float rim = 1. - abs(dot(normal, normalize(vViewPosition)));
      diffuseColor.a = mix(opacity, .96, rim*rim);
      #include <opaque_fragment>
    `);
  };
  jet.traverse(part => {
    if (!part.isMesh) return;
    part.castShadow = !part.material.transparent;
    part.receiveShadow = true;
    if (part.material.map) part.material.map.anisotropy = 4;
    if (part.material.transparent) part.material.depthWrite = false;
  });
  jet.position.copy(controls.target);
  jet.rotation.set(0, previewYaw, .30, 'YXZ');
  scene.add(jet);
  // The shadow is static in preview and follows the jet in flight.
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.autoUpdate = false;
  renderer.shadowMap.needsUpdate = true;
  renderer.shadowMap.type = T.PCFShadowMap;

  let queued = false, last = 0, frames = 0, start = 0;
  function schedule(){
    if (!queued) { queued = true; requestAnimationFrame(draw); }
  }
  function draw(now) {
    queued = false;
    const dt = now-last;
    last = now;
    if (dt > 160 || !start) { frames = 0; start = now; }
    frames++;
    if (now-start >= 600) {
      $('#fps').textContent = Math.round((frames-1)*1000/(now-start)) + ' FPS';
      frames = 1; start = now;
    }
    const seconds = Math.min(dt/1000,.05);
    if (plane) fly(seconds, now);
    else if (controls.update(seconds) || controls.autoRotate) schedule();
    updateDetail(camera.position, now * .001);
    updateForest?.(camera.position);
    renderer.render(scene, camera);
  }
  function resize(){
    camera.aspect = innerWidth / innerHeight;
    camera.near = plane?.view === 1 ? .12 : .4;
    camera.fov = plane ? Math.max([51,78,44][plane.view], 2*Math.atan(.38/camera.aspect)*180/Math.PI)
      : Math.max(42, 2*Math.atan(.48/camera.aspect)*180/Math.PI);
    camera.updateProjectionMatrix();
    renderer.setPixelRatio(Math.min(devicePixelRatio,2, Math.sqrt(2800000/(innerWidth*innerHeight))));
    renderer.setSize(innerWidth,innerHeight,false);
    schedule();
  }
  function spin(enabled){
    controls.autoRotate = enabled;
    $('#spin').setAttribute('aria-pressed',String(enabled));
    if (enabled) schedule();
  }
  const presets = document.querySelectorAll('[data-view]');
  function select(i) { presets.forEach((button,j)=>button.classList.toggle('on',j===i)); }
  function view(i) {
    spin(false);
    controls.enableDamping = false;
    controls.update();
    const offset = [new T.Vector3(6.4,4.4,-21.5),new T.Vector3(0,2.3,21.8),new T.Vector3(-25.5,-5.9,0),new T.Vector3(0,40,.01)][i];
    if (lakeside && !i) offset.set(-19.7,6.7,15.7);
    else if (matterhorn && !i) offset.set(18.4,1.65,-13.3);
    if (i) offset.applyAxisAngle(new T.Vector3(0,1,0),jet.rotation.y);
    camera.position.copy(controls.target).add(offset);
    controls.update();
    controls.enableDamping = true;
    select(i);
    schedule();
  }
  controls.addEventListener('change',schedule);
  controls.addEventListener('start',()=>{spin(false); select(-1);});
  presets.forEach((button,i)=>button.onclick=()=>view(i));
  $('#home').onclick=canvas.ondblclick=()=>{if (!plane) view(0);};
  $('#spin').onclick=()=>{select(-1);spin(!controls.autoRotate);};
  $('#full').onclick=()=>document.fullscreenElement ? document.exitFullscreen() : document.documentElement.requestFullscreen();
  window.addEventListener('resize',resize);
  const updateBurners = burners(jet);
  const updateSurfaces = controlSurfaces(jet);
  const keys = new Set();
  const cams = document.querySelectorAll('[data-cam]');
  let plane, stick, thrust = false, hudTime = 0;

  function clearInput() {
    keys.clear();
    stick = null;
    thrust = false;
  }
  function toggleFlight() {
    clearInput();
    spin(false);
    plane = plane ? null : launch(matterhorn, lakeside);
    controls.enabled = !plane;
    document.body.classList.toggle('flying', !!plane);
    $('#preview').hidden = !!plane;
    $('#hud').hidden = !plane;
    $('#fly').textContent = plane ? '返回预览' : '开始飞行';
    $('#fly').blur();
    canvas.setAttribute('aria-label', plane ? '拖动操纵战机，点击桶滚' : '拖动环绕 F-22，滚轮缩放，双击复位');
    if (plane) {
      hudTime = 0;
      $('#pause').textContent = '暂停';
      changeCamera(0);
    } else {
      updateSurfaces();
      updateBurners(null, 0);
      jet.position.copy(controls.target);
      jet.rotation.set(0, previewYaw, .30, 'YXZ');
      positionSun(jet.position);
      renderer.shadowMap.needsUpdate = true;
      view(0);
      resize();
    }
  }
  function changeCamera(i) {
    plane.view = i;
    cams.forEach((button,j)=>button.classList.toggle('on',j===i));
    resize();
  }
  function pause() {
    clearInput();
    plane.paused = !plane.paused;
    $('#pause').textContent = plane.paused ? '继续' : '暂停';
    hudTime = 0;
    schedule();
  }
  function roll() {
    if (!plane.paused) beginRoll(plane, plane.bank < 0 ? -1 : 1);
  }
  function fly(dt, now) {
    if (!plane.paused) {
      const down = (a,b) => Number(keys.has(a) || keys.has(b));
      const x = down('ArrowRight','KeyD') - down('ArrowLeft','KeyA');
      const y = down('ArrowDown','KeyS') - down('ArrowUp','KeyW');
      advance(plane, dt, x || stick?.x || 0, y || stick?.y || 0,
        thrust || down('ShiftLeft','ShiftRight') || (stick?.mouse && now-stick.start > 240), elevation);
      updateSurfaces(plane);
      schedule();
    }
    follow(plane, jet, camera);
    positionSun(jet.position);
    renderer.shadowMap.needsUpdate = true;
    updateBurners(plane, plane.paused ? 0 : dt);
    if (now >= hudTime) {
      hudTime = now + 80;
      $('#speed').textContent = Math.round(plane.kts);
      $('#heading').textContent = String(plane.heading).padStart(3,'0');
      $('#alt').textContent = Math.round(plane.alt);
      $('#agl').textContent = Math.round(plane.agl);
      $('#boost').classList.toggle('on', plane.boost > .06);
      $('#notice').textContent = plane.paused ? '飞行暂停' : plane.returning ? '接近边界 · 自动回转'
        : plane.assist ? '地形避让' : plane.boost > .5 ? '加力开启' : '';
    }
  }
  $('#fly').onclick = toggleFlight;
  $('#pause').onclick = pause;
  $('#roll').onclick = roll;
  cams.forEach((button,i)=>button.onclick=()=>changeCamera(i));
  $('#boost').onpointerdown = e => {
    e.currentTarget.setPointerCapture(e.pointerId);
    thrust = true;
  };
  $('#boost').onlostpointercapture = () => thrust = false;

  canvas.addEventListener('pointerdown', e => {
    if (!plane || plane.paused || e.button !== 0) return;
    canvas.setPointerCapture(e.pointerId);
    stick = { id:e.pointerId, mouse:e.pointerType==='mouse', start:performance.now(),
      left:e.clientX, top:e.clientY, x:0, y:0 };
  });
  canvas.addEventListener('pointermove', e => {
    if (stick?.id !== e.pointerId) return;
    const scale = Math.min(innerWidth,innerHeight)*.19;
    stick.x = (e.clientX-stick.left)/scale;
    stick.y = (e.clientY-stick.top)/scale;
  });
  canvas.addEventListener('pointerup', e => {
    if (stick?.id !== e.pointerId) return;
    if (performance.now()-stick.start < 240 && Math.hypot(stick.x,stick.y)<.1) roll();
    stick = null;
  });
  canvas.addEventListener('lostpointercapture', e => {
    if (stick?.id === e.pointerId) stick = null;
  });
  window.addEventListener('keydown', e => {
    if (e.metaKey || e.ctrlKey || e.altKey) return;
    if (e.code==='Enter' && (plane || !(e.target instanceof HTMLButtonElement))) {
      e.preventDefault();
      if (!e.repeat) toggleFlight();
      return;
    }
    if (!plane) {
      if (e.code==='KeyR') view(0);
      return;
    }
    if (e.code==='Space' || e.code.startsWith('Arrow')) e.preventDefault();
    if (e.repeat) return;
    if (e.code==='KeyP') pause();
    if (e.code==='KeyR') roll();
    if (e.code==='Space') changeCamera((plane.view+1)%3);
    if (!plane.paused) keys.add(e.code);
  });
  window.addEventListener('keyup', e => keys.delete(e.code));
  window.addEventListener('blur', clearInput);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden && plane && !plane.paused) pause();
  });

  resize();
  view(0);
  renderer.render(scene, camera);
  $('#loading').hidden = true;
}
preview().catch(e => {
  console.error(e);
  $('#loading').textContent = '场景加载失败，请刷新重试。' + e.message;
});
