import { burners, controlSurfaces } from './flight.js';
import * as T from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { HDRLoader } from 'three/addons/loaders/HDRLoader.js';
import { landscape, forest } from './terrain.js';
import { advanceFlight, launchFree, levelFlight } from './ridge/flight.js';
import { flightView } from './ridge/view.js';
import { newRidge, advanceRidge } from './ridge/race.js';
import { ridgeView } from './ridge/ridge-view.js';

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
    if (plane) fly(dt/1000);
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
  const heldActions = new Set();
  const airspace = flightView(scene,elevation);
  const ridgeDisplay = ridgeView(scene);
  let plane = null, ridge = null, stick = null;
  ridgeDisplay.reset(null);
  airspace.reset(null);

  function clearInput(keepBoost = false) {
    for (const key of keys) {
      if (!keepBoost || !key.startsWith('Shift')) keys.delete(key);
    }
    for (const action of heldActions) {
      if (!keepBoost || action !== 'boost') heldActions.delete(action);
    }
    stick = null;
  }

  const canPilot = () => plane && !plane.stop && (!ridge || ridge.phase === 'running');
  const modeName = () => ridge ? '雪脊回旋' : '自由飞行';
  function setFlight(mode) {
    if (mode === 'ridge' && (!matterhorn || lakeside)) {
      location.href = location.pathname + '?mode=ridge';
      return;
    }
    const enabled = mode !== 'preview';
    clearInput(enabled);
    spin(false);
    ridge = mode === 'ridge' ? newRidge(elevation) : null;
    plane = mode === 'free' ? launchFree(elevation,$('#map').value) : ridge?.plane ?? null;
    airspace.reset(plane);
    ridgeDisplay.reset(ridge);
    controls.enabled = !enabled;
    document.body.classList.toggle('flying',enabled);
    $('#preview').hidden = enabled;
    $('#hud').hidden = !enabled;
    $('#freeFly').hidden = enabled;
    $('#fly').textContent = enabled ? '返回预览' : '雪脊回旋';
    $('#fly').title = enabled ? '返回预览 (Esc)' : '雪脊回旋 (Enter)';
    document.activeElement?.blur();
    canvas.setAttribute('aria-label',enabled ? modeName()+'，拖动操纵，Q 或 E 滚转，F 改平' : '拖动环绕 F-22，滚轮缩放，双击复位');
    if (!enabled) {
      updateSurfaces();
      updateBurners(null,0);
      jet.position.copy(controls.target);
      jet.rotation.set(0,previewYaw,.30,'YXZ');
      positionSun(jet.position);
      renderer.shadowMap.needsUpdate = true;
      view(0);
    }
    last = performance.now();
    resize();
  }
  function startRidge() {
    if (ridge.phase !== 'ready') setFlight('ridge');
    ridge.phase = 'running';
    last = performance.now();
    schedule();
  }
  function restart() {
    if (ridge) startRidge();
    else setFlight('free');
  }
  function pause() {
    if (!canPilot()) return;
    clearInput(true);
    plane.paused = !plane.paused;
    last = performance.now();
    schedule();
  }
  function changeCamera() {
    stick = null;
    plane.view = (plane.view+1)%3;
    resize();
  }

  function fly(delta) {
    const down = (a,b) => Number(keys.has(a) || keys.has(b));
    const input = {
      x: down('ArrowRight','KeyD')-down('ArrowLeft','KeyA') || stick?.x || 0,
      y: down('ArrowUp','KeyW')-down('ArrowDown','KeyS') || -(stick?.y || 0),
      boost: !!down('ShiftLeft','ShiftRight') || heldActions.has('boost'),
      brake: keys.has('KeyB') || heldActions.has('brake'),
      roll: Number(keys.has('KeyE') || heldActions.has('right')) - Number(keys.has('KeyQ') || heldActions.has('left'))
    };
    const dt = plane.paused ? 0 : Math.max(0,Math.min(delta,.1));
    if (ridge) {
      const phase = ridge.phase;
      advanceRidge(ridge,dt,input,elevation,airspace.record);
      if (phase !== ridge.phase) {
        clearInput(true);
        if (phase === 'retry') airspace.reset(plane);
      }
    } else {
      advanceFlight(plane,dt,input,elevation,airspace.record);
    }
    updateSurfaces(plane);
    airspace.draw(plane,jet,camera,input,modeName());
    if (ridge) ridgeDisplay.draw(ridge,camera);
    positionSun(jet.position);
    renderer.shadowMap.needsUpdate = true;
    updateBurners(plane,dt);
    if ((canPilot() || ridge?.phase === 'retry') && !plane.paused) schedule();
  }

  $('#fly').onclick = () => setFlight(plane ? 'preview' : 'ridge');
  $('#freeFly').onclick = () => setFlight('free');
  $('#guide').onclick = () => {
    if (plane && !plane.paused) pause();
  };
  $('#ridgePlay').onclick = startRidge;
  $('#flightRestart').onclick = restart;
  $('#flightPause').onclick = pause;
  $('#flightCamera').onclick = changeCamera;
  for (const button of document.querySelectorAll('[data-flight]')) {
    const action = button.dataset.flight;
    button.onpointerdown = e => {
      if (!canPilot() || plane.paused) return;
      if (action === 'level') return levelFlight(plane);
      button.setPointerCapture(e.pointerId);
      heldActions.add(action);
    };
    button.onlostpointercapture = () => heldActions.delete(action);
  }
  canvas.addEventListener('pointerdown', e => {
    if (!plane || (ridge && ridge.phase !== 'running') || e.button !== 0) return;
    if ((plane.paused || plane.stop) && plane.view !== 2) return;
    canvas.setPointerCapture(e.pointerId);
    stick = {id:e.pointerId, left:e.clientX, top:e.clientY, x:0, y:0};
  });
  canvas.addEventListener('pointermove', e => {
    if (stick?.id !== e.pointerId) return;
    if (plane.view === 2) {
      airspace.orbit((stick.left-e.clientX)*5/innerWidth,(e.clientY-stick.top)*3/innerHeight);
      stick.left = e.clientX;
      stick.top = e.clientY;
      schedule();
      return;
    }
    const scale = Math.min(innerWidth,innerHeight)*.19;
    stick.x = (e.clientX-stick.left)/scale;
    stick.y = (e.clientY-stick.top)/scale;
  });
  canvas.addEventListener('lostpointercapture', e => {
    if (stick?.id === e.pointerId) stick = null;
  });
  window.addEventListener('keydown', e => {
    if (e.metaKey || e.ctrlKey || e.altKey) return;
    if (!plane) {
      if (e.repeat || e.target.closest('button,select,a')) return;
      if (e.code === 'Enter') setFlight('ridge');
      if (e.code === 'KeyR') view(0);
      return;
    }
    if (e.code.startsWith('Arrow') || ['Space','Enter','Escape'].includes(e.code)) e.preventDefault();
    if (e.repeat) return;
    if (e.code === 'Escape' || (!ridge && e.code === 'Enter')) return setFlight('preview');
    if (e.code === 'KeyR') return restart();
    if (ridge && ridge.phase !== 'running') {
      if (e.code.startsWith('Shift')) keys.add(e.code);
      if (e.code === 'Enter' && ridge.phase !== 'retry') startRidge();
      return;
    }
    if (e.code === 'Enter' || e.code === 'KeyP') return pause();
    if (e.code === 'Space') return changeCamera();
    if (plane.paused || plane.stop) return;
    if (e.code === 'KeyF') levelFlight(plane);
    keys.add(e.code);
  });
  window.addEventListener('keyup', e => keys.delete(e.code));
  window.addEventListener('blur', () => clearInput());
  document.addEventListener('visibilitychange', () => {
    if (document.hidden && plane && !plane.paused) pause();
  });

  resize();
  view(0);
  renderer.render(scene,camera);
  $('#loading').hidden = true;
  const mode = new URLSearchParams(location.search).get('mode');
  if (mode === 'ridge' || mode === 'free') setFlight(mode);
}
preview().catch(e => {
  console.error(e);
  $('#loading').textContent = '场景加载失败，请刷新重试。' + e.message;
});
