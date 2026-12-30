import {Box3,MathUtils,Vector3} from 'three';
import {Line2} from 'three/addons/lines/Line2.js';
import {LineGeometry} from 'three/addons/lines/LineGeometry.js';
import {LineMaterial} from 'three/addons/lines/LineMaterial.js';
import {vapor} from './vapor.js';

const {RAD2DEG:deg}=MathUtils;
const $=id=>document.getElementById(id);
const up=new Vector3(), screen=new Vector3(), offset=new Vector3();

export function flightCamera(p,jet,camera){
  jet.position.set(p.x,p.alt,p.z);
  jet.quaternion.copy(p.pose);
  if(p.view===1){
    camera.position.set(0,1.19,-5.94).applyQuaternion(p.pose).add(jet.position);
    camera.quaternion.copy(p.pose);
  }else{
    camera.quaternion.copy(p.chase);
    camera.rotateZ(-p.bankLag);
    camera.rotateX(-.075);
    camera.position.set(0,3.6,31+3*p.rush).applyQuaternion(camera.quaternion).add(jet.position);
  }
  camera.fov=Math.max((p.view===1?78:54)+10*p.rush-3*p.brake,2*Math.atan(.4/camera.aspect)*deg);
  camera.updateProjectionMatrix();
}

// Fixed-time samples of the actual flight path, retained even in cockpit view.
function history(scene,elevation){
  const count=201;
  const geometry=new LineGeometry().setPositions(new Float32Array((count+1)*3));
  function stroke(color,linewidth,order){
    const line=new Line2(geometry,new LineMaterial({color,linewidth,toneMapped:false,depthWrite:false}));
    line.frustumCulled=false;
    line.visible=false;
    line.renderOrder=order;
    scene.add(line);
    return line;
  }
  // The sky is drawn at order 10. Draw over it, keeping terrain depth.
  const outline=stroke(0x0a4557,5,11),path=stroke(0x64ffe8,3,12);
  const points=Array.from({length:count},()=>new Vector3());
  const bounds=new Box3(),center=new Vector3(),eye=new Vector3();
  let size=0,head=0,last=0,angle=0,tilt=0;
  function orbit(dx,dy){
    angle+=dx;
    tilt=MathUtils.clamp(tilt+dy,-1.45,1.45);
    eye.setFromSphericalCoords(1,Math.PI/2-tilt,angle);
  }
  function record(p){
    if(size&&p.clock-last<.05-1e-8)return;
    points[head].set(p.x,p.alt,p.z);
    last=p.clock;
    head=(head+1)%count;
    size=Math.min(count,size+1);
  }
  function reset(p){
    path.visible=outline.visible=false;
    size=head=0;
    if(p){
      angle=Math.PI/2-p.hdg+.3;
      tilt=.25;
      orbit(0,0);
      record(p);
    }
    $('flightMarker').hidden=true;
  }
  function draw(p,camera,jet){
    const active=p.view===2;
    $('flightMarker').hidden=!active;
    path.visible=outline.visible=active&&size>1;
    if(!active)return;
    const {instanceStart,instanceEnd}=geometry.attributes;
    bounds.makeEmpty();
    for(let i=0;i<size;i++){
      const point=points[(head-size+i+count)%count];
      bounds.expandByPoint(point);
      if(i)instanceEnd.setXYZ(i-1,point.x,point.y,point.z);
      instanceStart.setXYZ(i,point.x,point.y,point.z);
    }
    bounds.expandByPoint(jet.position);
    instanceEnd.setXYZ(size-1,p.x,p.alt,p.z);
    geometry.instanceCount=p.clock-last>1e-8?size:size-1;
    instanceStart.needsUpdate=true;
    bounds.getCenter(center);
    const radius=Math.max(70,bounds.getSize(offset).length()*.5);
    camera.fov=50;
    const distance=radius*3.1/Math.min(1,camera.aspect);
    camera.position.copy(center).addScaledVector(eye,distance);
    camera.position.y=Math.max(camera.position.y,elevation(camera.position.x,camera.position.z)+65);
    camera.lookAt(center);
    camera.updateProjectionMatrix();
    camera.updateMatrixWorld();
    screen.copy(jet.position).project(camera);
    $('flightMarker').style.left=(50+50*screen.x)+'%';
    $('flightMarker').style.top=(50-50*screen.y)+'%';
  }
  return {reset,record,draw,orbit};
}

export function flightView(scene,elevation){
  const effects=vapor(scene),trail=history(scene,elevation);
  const actions=document.querySelectorAll('[data-flight]');
  function reset(p){
    effects(null);
    trail.reset(p);
  }
  function draw(p,jet,camera,input,modeName){
    flightCamera(p,jet,camera);
    effects(p);
    trail.draw(p,camera,jet);
    // Project the canopy into camera space. The arrow always points in
    // the direction pulling the stick will turn the velocity vector.
    up.set(0,1,0).applyQuaternion(p.pose);
    const x=up.dot(screen.set(1,0,0).applyQuaternion(camera.quaternion));
    const y=up.dot(screen.set(0,1,0).applyQuaternion(camera.quaternion));
    $('flightPull').setAttribute('transform','rotate('+Math.atan2(x,y)*deg+')');
    $('flightGauge').hidden=p.view===2;
    const bank=Math.round(p.bank*deg),pitch=Math.round(p.pitch*deg);
    $('flightBank').textContent=Math.abs(pitch)>=89?'垂直':(bank<0?'左 ':bank>0?'右 ':'')+Math.abs(bank)+'°';
    $('flightPitch').textContent='俯仰 '+(pitch>0?'+':'')+pitch+'°';
    $('flightMode').textContent=[modeName,'座舱','航迹 · 最近 10 秒'][p.view];
    $('flightTips').textContent=p.view===2?'拖动画面旋转航迹　·　按 P 暂停观察':'↑ 拉杆　↓ 推杆　← → 转向　·　转向时按 ↑ 急转';
    $('flightState').textContent=p.stop?p.stop+' · 按 R 重飞':p.paused?'已暂停 · P 继续':
      p.alert?'注意地形':Math.hypot(p.x,p.z)>p.range-1200?'接近地图边界':
      p.recovery?'改平中':p.brake>.5?'减速':p.boost>.5?'加力中':'';
    $('flightState').classList.toggle('danger',!!p.stop||p.alert);
    $('flightPause').textContent=p.paused?'继续 P':'暂停 P';
    $('flightPause').disabled=!!p.stop;
    for(const el of actions){
      const key=el.dataset.flight;
      el.classList.toggle('active',key==='left'?input.roll<0:key==='right'?input.roll>0:
        key==='level'?!!p.recovery:key==='boost'?input.boost&&!input.brake:input.brake);
    }
    const rate=Math.round(p.acceleration/.514444);
    $('flightTrend').textContent=Math.abs(rate)<3?'':(rate>0?'▲ +':'▼ ')+rate+' KT/s';
    $('flightTrend').classList.toggle('slower',rate<0);
    $('instruments').style.setProperty('--strain',p.view===2?0:MathUtils.smoothstep(p.load,.68,1.3)*.47);
    $('speed').textContent=Math.round(p.kts);
    $('heading').textContent=String(p.heading).padStart(3,'0');
    $('alt').textContent=Math.round(p.alt);
    $('agl').textContent=Math.round(p.agl);
  }
  return {reset,draw,record:trail.record,orbit:trail.orbit};
}
