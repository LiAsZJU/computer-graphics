import {Vector3,Quaternion,MathUtils} from 'three';
import {crossing} from './collision.js';
import {createPlane,advanceFlight} from './flight.js';
import {gates,origin,initialHeading} from './route.js';

const vertical=new Vector3(0,1,0),worldUp=new Vector3(),pos=new Vector3();
const position=p=>pos.set(p.x,p.alt,p.z);
export const rewards={knife:200,invert:250,flat:150,roll:300};

function place(r,elevation){
  const p=r.plane;
  const from=gates[r.index-1]?.center??origin;
  // Face through the previous gate. The pilot still has to make the bend.
  const pose=r.index?gates[r.index-1].frame:
    new Quaternion().setFromAxisAngle(vertical,-initialHeading);
  Object.assign(p,createPlane(elevation,from,pose),{view:p.view??0});
  r.previous.copy(from);
  r.closest=from.distanceTo(gates[r.index].center);
  r.travel=r.spin=0;
}

export function newRidge(elevation){
  const r={plane:{},phase:'ready',index:0,elapsed:0,hits:0,score:0,
    perfect:0,bonus:0,delay:0,previous:new Vector3(),flash:'',until:0};
  place(r,elevation);
  return r;
}

export function aligned(r,g){
  const up=worldUp.set(0,1,0).applyQuaternion(r.plane.pose);
  const limit=Math.cos(22*MathUtils.DEG2RAD);
  switch(g.kind){
    case 'knife':return Math.abs(up.y)<Math.sin(22*MathUtils.DEG2RAD);
    case 'invert':return -up.y>limit;
    case 'flat':return up.y>limit;
    case 'roll':return Math.abs(r.spin)>=355;
    default:return false;
  }
}

function missed(r,reason){
  r.phase='retry';
  r.hits++;
  r.delay=1.2;
  r.flash=reason+'　+2 s';
}

function check(r,p){
  const g=gates[r.index],here=position(p);
  r.elapsed+=1/120;
  r.spin+=p.rollDelta*MathUtils.RAD2DEG;
  r.travel+=r.previous.distanceTo(here);
  const range=g.center.distanceTo(here);
  r.closest=Math.min(r.closest,range);
  const hit=crossing(r.previous,here,g);
  if(hit?.inside){
    const offset=here.lerp(r.previous,1-hit.t).distanceTo(g.center);
    const perfect=offset<=g.radius*.35;
    const bonus=aligned(r,g)?rewards[g.kind]:0;
    const points=100+50*perfect+bonus;
    r.score+=points;
    r.perfect+=Number(perfect);
    r.bonus+=Number(!!bonus);
    r.flash=(bonus?'特技':perfect?'正中':'通过')+' +'+points;
    r.until=r.elapsed+.75;
    r.index++;
    r.travel=r.spin=0;
    if(r.index===gates.length)r.phase='won';
    else r.closest=gates[r.index].center.distanceTo(position(p));
  }else if(hit||range>r.closest+300||r.travel>g.distance*2+300)missed(r,'漏环');
  r.previous.copy(position(p));
}

// Only observe the flight integrator. Retry from the previous ring
// with a clean approach to the missed one. Points are paid once per gate.
export function advanceRidge(r,dt,input,elevation,record){
  const p=r.plane;
  if(p.paused||r.phase==='ready'||r.phase==='won')return;
  if(r.phase==='retry'){
    r.delay-=dt;
    if(r.delay<=0){
      place(r,elevation);
      r.phase='running';
      r.until=0;
    }
    return;
  }
  advanceFlight(p,dt,input,elevation,()=>{
    record?.(p);
    check(r,p);
    return r.phase==='running';
  });
  if(p.stop)missed(r,p.stop);
}
