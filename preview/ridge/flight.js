import {MathUtils, Quaternion, Vector3} from 'three';
import {terrainHit} from './collision.js';

const {clamp,damp,DEG2RAD:rad,RAD2DEG:deg}=MathUtils;
const responseRate=26, rollRate=150*rad;
const dt=1/120, vertical=new Vector3(0,1,0);
const nose=new Vector3(0,0,-1);
const axis=new Vector3(), up=new Vector3(), right=new Vector3(), before=new Vector3(), after=new Vector3();
const delta=new Quaternion(), oldForward=new Vector3();
const stick=v=>Math.sign(v)*clamp((Math.abs(v)-.06)/.94,0,1)**1.35;

// Signed angle relative to the horizon, positive when the right wing is low.
function bankOf(q){
  up.set(0,1,0).applyQuaternion(q);
  right.set(1,0,0).applyQuaternion(q);
  return Math.atan2(-right.y,up.y);
}

// Start clear of the valley floor so a descending half-loop is practicable.
const starts={
  matterhorn:    {x:4550,z:-3200,alt:3900,heading:Math.PI+.54,range:44000},
  placemoulin:   {x:-13060,z:9500,alt:2530,heading:.89,range:44000},
  lauterbrunnen: {x:240,z:-2750,alt:1900,heading:Math.PI+.095,range:7600}
};

export function launchFree(elevation,map){
  const {x,z,alt,heading,range}=starts[map]??starts.matterhorn;
  const position=new Vector3(x,Math.max(alt,elevation(x,z)+1050),z);
  const pose=new Quaternion().setFromAxisAngle(vertical,-heading);
  return createPlane(elevation,position,pose,range);
}

export function createPlane(elevation,position,pose,range=44000){
  const {x,y:alt,z}=position;
  const forward=new Vector3(0,0,-1).applyQuaternion(pose);
  const hdg=Math.atan2(forward.x,-forward.z);
  return {x,alt,z,hdg,range,view:0,paused:false,bank:bankOf(pose),
    pitch:Math.asin(clamp(forward.y,-1,1)),climb:220*forward.y,boost:0,
    pose:pose.clone(),forward,frame:pose.clone(),chase:pose.clone(),
    clock:0,accumulator:0,agl:alt-elevation(x,z),speed:220,kts:220/.514444,
    heading:(Math.round(hdg*deg)+360)%360,steer:0,pull:0,spin:0,brake:0,
    turnBank:0,rollDelta:0,rolling:false,snap:0,acceleration:0,load:0,bankLag:0,rush:0,
    recovery:null,stop:'',settled:0,alert:false};
}

// Keep translating during recovery.
export function levelFlight(p){
  if(p.paused||p.stop||p.recovery)return;
  const to=new Quaternion().setFromAxisAngle(vertical,-p.hdg);
  p.recovery={from:p.pose.clone(),to,t:0,duration:.28+.45*p.pose.angleTo(to)/Math.PI};
  p.pull=p.steer=p.spin=p.turnBank=p.snap=0;
  p.rolling=false;
}

function roll(p,input){
  const command=clamp(input.roll||0,-1,1);
  if(command||input.x||input.y)p.snap=0;
  // Capture only on release, never on a fly-through or near the vertical
  // where a horizon-relative roll angle is ill-defined.
  else if(p.rolling&&Math.abs(p.forward.y)<.96&&Math.abs(p.turnBank)+Math.abs(p.pull)<.02){
    const gap=Math.round(p.bank/(Math.PI/2))*Math.PI/2-p.bank;
    if(Math.abs(gap)<=6*rad){
      p.snap=gap;
      p.spin=0;
    }
  }
  p.rolling=!!command;
  p.spin=damp(p.spin,command,responseRate,dt);
  const correction=damp(0,p.snap,20,dt);
  p.snap-=correction;
  return p.spin*rollRate*dt+correction;
}

function orient(p,input){
  p.rollDelta=0;
  if(p.recovery){
    const r=p.recovery;
    r.t=Math.min(1,r.t+dt/r.duration);
    p.pose.slerpQuaternions(r.from,r.to,r.t*r.t*(3-2*r.t));
    if(r.t===1)p.recovery=null;
    return;
  }
  p.rollDelta=roll(p,input);
  p.pull=damp(p.pull,stick(input.y||0),responseRate,dt);
  p.steer=damp(p.steer,stick(input.x||0),16,dt);
  // Remove last step's coordinated bank before steering. It must not
  // accumulate with manual roll, even when the turn is held for seconds.
  const previous=p.turnBank;
  p.pose.multiply(delta.setFromAxisAngle(nose,-previous));
  const pull=Math.max(0,p.pull);
  const target=p.steer*(52+30*pull)*rad;
  p.turnBank=damp(previous,target,input.x?4.6:6.8,dt);
  const lean=(previous+p.turnBank)/2;
  // Steering follows the manually rolled frame. Pull follows the canopy,
  // so more of it goes into the turn as the automatic bank builds.
  const response=clamp(230/p.speed,.78,1);
  const pitch=p.pull*72*response;
  const yaw=p.steer*(22+15*Math.abs(Math.sin(lean)))*(1-.56*pull)*response;
  // During a coordinated turn pull primarily tightens the turn. Cancel
  // precession of the unbanked frame, fading out near the vertical.
  const coordination=Math.abs(p.steer);
  const a=pitch*Math.cos(lean)*(1-.89*coordination*pull);
  const b=yaw+pitch*Math.sin(lean);
  const bank=p.bank-previous;
  const hold=coordination*(1-MathUtils.smoothstep(Math.abs(p.forward.y),.68,.94));
  const precession=hold*(a*Math.sin(bank)+b*Math.cos(bank))*Math.tan(p.pitch);
  axis.set(a*rad*dt,-b*rad*dt,precession*rad*dt-p.rollDelta);
  const angle=axis.length();
  if(angle>0)p.pose.multiply(delta.setFromAxisAngle(axis.normalize(),angle)).normalize();
  p.pose.multiply(delta.setFromAxisAngle(nose,p.turnBank));
}

function track(p){
  // Parallel transport through the vertical. Add only a small, delayed
  // roll to the chase view, leaving the cockpit rigidly attached.
  p.frame.premultiply(delta.setFromUnitVectors(oldForward,p.forward)).normalize();
  p.settled=Math.abs(p.pull)+Math.abs(p.steer)>.1||p.recovery?0:p.settled+dt;
  if(p.settled>.22&&Math.abs(p.forward.y)<.96){
    const error=bankOf(p.frame);
    p.frame.multiply(delta.setFromAxisAngle(axis.set(0,0,1),clamp(error*4,-2.3,2.3)*dt));
  }
  p.chase.slerp(p.frame,1-Math.exp(-14*dt));
  p.bankLag=damp(p.bankLag,.16*p.turnBank+.115*p.spin,6,dt);
  const speed=MathUtils.smoothstep(p.speed,190,360);
  const low=1-MathUtils.smoothstep(p.agl,30,230);
  p.rush=damp(p.rush,speed*(1+.45*Math.max(0,-p.forward.y))+.48*low*(.5+speed),5,dt);
}

function step(p,input,elevation){
  p.clock+=dt;
  p.brake=damp(p.brake,input.brake?1:0,9,dt);
  p.boost=damp(p.boost,input.boost&&!input.brake?1:0,7,dt);
  oldForward.copy(p.forward);
  orient(p,input);
  p.forward.set(0,0,-1).applyQuaternion(p.pose);
  // Use curvature of the actual path. Axial rolls alone cost no speed.
  const turn=p.forward.distanceTo(oldForward)/dt;
  const strain=clamp(turn*p.speed/275,0,1.35);
  p.load=damp(p.load,strain,8,dt);
  const drive=1.15+.5*p.boost+1.5*p.brake;
  const target=220+115*p.boost-95*p.brake;
  const loss=33*p.forward.y+19*strain*strain;
  const speed=clamp(damp(p.speed,target-loss/drive,drive,dt),100,380);
  p.acceleration=damp(p.acceleration,(speed-p.speed)/dt,6,dt);
  p.speed=speed;
  p.kts=speed/.514444;
  before.set(p.x,p.alt,p.z);
  after.copy(before).addScaledVector(p.forward,p.speed*dt);
  if(terrainHit(before,after,elevation)<=1)p.stop='触地';
  else if(Math.hypot(after.x,after.z)>p.range)p.stop='飞出地图';
  else if(after.y>10500)p.stop='到达空域上限';
  if(p.stop)return;
  p.x=after.x;p.z=after.z;p.alt=after.y;
  p.agl=p.alt-elevation(p.x,p.z);
  p.climb=p.forward.y*p.speed;
  if(Math.abs(p.forward.y)<.99999){
    p.hdg=Math.atan2(p.forward.x,-p.forward.z);
    p.bank=bankOf(p.pose);
  }
  p.heading=(Math.round(p.hdg*deg)+360)%360;
  p.pitch=Math.asin(clamp(p.forward.y,-1,1));
  p.aileron=clamp(22*p.spin+12*(p.steer-p.turnBank/(52*rad)),-24,24);
  p.tailPitch=13*p.pull;
  p.rudder=13*p.steer;
  p.flap=8*p.brake;
  track(p);
}

export function advanceFlight(p,seconds,input,elevation,record){
  if(p.paused||p.stop)return;
  p.accumulator+=seconds;
  while(p.accumulator>=dt-1e-10&&!p.stop){
    p.accumulator-=dt;
    step(p,input,elevation);
    if(!p.stop&&record?.(p)===false)break;
  }
  // Warn without changing the path, including during low inverted passes.
  p.alert=p.agl<45;
  for(let i=1;i<=10&&!p.alert;i++){
    const t=i*.15;
    const x=p.x+p.forward.x*p.speed*t,z=p.z+p.forward.z*p.speed*t;
    p.alert=p.alt+p.climb*t-elevation(x,z)<32;
  }
}
