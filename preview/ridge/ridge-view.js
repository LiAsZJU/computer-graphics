import {Quaternion,Vector3} from 'three';
import {singleHoop} from './hoop.js';
import {gates,lengthMetres} from './route.js';
import {aligned,rewards} from './race.js';

const $=id=>document.getElementById(id);
const names={knife:'侧飞',flat:'正飞',invert:'倒飞',roll:'横滚一周',finish:'终点'};
const time=r=>(r.elapsed+2*r.hits).toFixed(2)+' s';
const distance=new Vector3(),aim=new Vector3(),screen=new Vector3(),inverse=new Quaternion();

export function ridgeView(scene){
  const hoop=singleHoop();
  scene.add(hoop.root);
  $('ridgeLength').textContent=(lengthMetres/1000).toFixed(1)+' km　/　'+gates.length+' 环';
  let phase;
  function reset(r){
    hoop.root.visible=false;
    $('ridgePanel').hidden=!r;
    $('ridgeCard').hidden=$('ridgeRun').hidden=true;
    $('ridgeArrow').hidden=true;
    phase=null;
  }
  function draw(r,camera){
    const p=r.plane,g=gates[r.index];
    const done=r.phase==='won',ready=r.phase==='ready';
    const playing=!done&&!ready;
    hoop.root.visible=!done&&p.view!==2;
    $('ridgeArrow').hidden=true;
    $('ridgeRun').hidden=!playing;
    $('ridgeCard').hidden=playing;
    if(!playing&&phase!==r.phase){
      $('ridgeIntro').hidden=done;
      $('ridgeResult').hidden=!done;
      $('ridgeTitle').textContent=done?'完赛　'+time(r):'雪脊回旋';
      $('ridgePlay').textContent=done?'再飞一次　Enter':'开始飞行　Enter';
      if(done){
        $('ridgeResult').textContent=r.score+' 分　·　正中 '+r.perfect+' 环　·　特技奖 '+r.bonus+' 次\n罚时 '+2*r.hits+' 秒';
        try{
          const key='skyline.ridge.time.v1';
          const best=Math.min(Number(localStorage.getItem(key))||Infinity,r.elapsed+2*r.hits);
          localStorage.setItem(key,String(best));
          $('ridgeResult').textContent+='　·　最快 '+best.toFixed(2)+' 秒';
        }catch{}
      }
    }
    phase=r.phase;
    if(done)return;
    distance.copy(g.center).sub(aim.set(p.x,p.alt,p.z));
    const range=distance.length();
    const toward=g.normal.dot(p.forward);
    const along=g.normal.dot(distance)/toward;
    const visible=toward>.01&&along>0;
    if(visible)aim.copy(p.forward).multiplyScalar(along).sub(distance).applyQuaternion(inverse.copy(g.frame).invert());
    const angle=g.kind==='knife'?-Math.PI/2:g.kind==='invert'?Math.PI:0;
    hoop.update(g,angle,r.elapsed,visible?aim.x:null,visible?aim.y:null);
    if(!playing)return;
    $('ridgeProgress').textContent=g.name+'　'+(r.index+1)+' / '+gates.length;
    $('ridgeClock').textContent=time(r)+'　'+r.score+' 分';
    $('ridgeBar').style.transform='scaleX('+r.index/gates.length+')';
    const bonus=rewards[g.kind];
    const action=bonus?(aligned(r,g)?'✓ ':'')+names[g.kind]+' +'+bonus:names[g.kind]||'';
    $('ridgeTarget').textContent=(action?action+'　':'')+Math.round(range)+' m';
    $('ridgeFlash').textContent=r.phase==='retry'||r.elapsed<r.until?r.flash:'';
    $('ridgeRun').classList.toggle('fault',r.phase==='retry');
    $('ridgeBend').textContent='';
    if(r.phase==='retry'){
      $('flightState').textContent='';
      return;
    }
    if(p.view===2)return;
    if(g.bend.length()>.14&&range<600){
      screen.copy(g.bend).applyQuaternion(inverse.copy(camera.quaternion).invert());
      const direction=Math.round(Math.atan2(-screen.y,screen.x)*4/Math.PI);
      $('ridgeBend').textContent='出环 '+'→↘↓↙←↖↑↗'[(direction+8)%8];
    }
    // The arrow is only a bearing to the current gate, even behind the jet.
    screen.copy(g.center).sub(camera.position).applyQuaternion(inverse.copy(camera.quaternion).invert());
    const height=-screen.z*Math.tan(camera.fov*Math.PI/360);
    if(Math.abs(screen.x)>height*camera.aspect*.83||Math.abs(screen.y)>height*.68){
      const a=Math.atan2(-screen.y,screen.x);
      const arrow=$('ridgeArrow');
      arrow.hidden=false;
      arrow.style.left=(50+37*Math.cos(a))+'%';
      arrow.style.top='max(var(--arrow-top),'+(50+29*Math.sin(a))+'%)';
      arrow.style.transform='translate(-50%,-50%) rotate('+a+'rad)';
    }
  }
  return {reset,draw};
}
