import test from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import * as T from 'three';
import {landscape} from '../preview/terrain.js';
import {advanceFlight,launchFree,levelFlight} from '../preview/ridge/flight.js';
import {flightCamera} from '../preview/ridge/view.js';

const data=readFileSync(new URL('../preview/assets/matterhorn/alps.bin',import.meta.url));
const textures=Object.fromEntries(['rock','cliff','meadow','region','aerial'].map(k=>[k,new T.Texture()]));
const {elevation}=landscape(new T.Scene(),new Uint16Array(data.buffer,data.byteOffset,data.length/2),textures,new T.Vector3());
const startPlane=()=>launchFree(elevation,'matterhorn');
const pos=p=>new T.Vector3(p.x,p.alt,p.z);
const near=(a,b,tolerance=.001)=>assert.ok(Math.abs(a-b)<tolerance,a+' vs '+b);
const fly=(p,t,input={},hz=30)=>{
  for(let i=0;i<Math.round(t*hz);i++)advanceFlight(p,1/hz,input,elevation);
  assert.equal(p.stop,'');
};

test('arbitrary roll stops, with no change to the flight direction or altitude',()=>{
  for(const duration of [.3,.6,1.2,2.4,5.1]){
    const p=startPlane(),start=p.pose.clone(),nose=p.forward.clone(),alt=p.alt;
    fly(p,duration,{roll:1});
    fly(p,.5);
    const target=start.clone().multiply(new T.Quaternion().setFromAxisAngle(new T.Vector3(0,0,-1),duration*150*Math.PI/180));
    near(p.pose.angleTo(target),0);
    near(p.forward.distanceTo(nose),0);
    near(p.alt,alt);
    near(p.chase.angleTo(start),0);
  }
});

test('pull turns toward the canopy in all four attitudes',()=>{
  for(const quarter of [0,1,-1,2]){
    const p=startPlane(),local=p.pose.clone().invert();
    fly(p,.6*Math.abs(quarter),{roll:Math.sign(quarter)});
    fly(p,.5);
    const start=pos(p);
    fly(p,1,{y:1});
    const offset=pos(p).sub(start).applyQuaternion(local);
    const angle=quarter*Math.PI/2;
    const radius=Math.hypot(offset.x,offset.y);
    assert.ok(radius>100);
    near(offset.x/radius,Math.sin(angle));
    near(offset.y/radius,Math.cos(angle));
  }
});

test('full pull loops through vertical without a camera flip, at different frame rates',()=>{
  for(const hz of [20,30,60,120]){
    const p=startPlane(),start=pos(p),initial=p.pose.clone();
    const camera=new T.PerspectiveCamera(55,1.6),jet=new T.Object3D();
    let peak=p.alt;
    for(let i=0;i<hz*5;i++){
      flightCamera(p,jet,camera);
      const q=camera.quaternion.clone();
      advanceFlight(p,1/hz,{y:1},elevation);
      flightCamera(p,jet,camera);
      assert.ok(camera.quaternion.angleTo(q)<1.5/hz);
      peak=Math.max(peak,p.alt);
    }
    fly(p,.5);
    near(p.pose.angleTo(initial),0);
    // The slower ascending half is smaller than the descending half.
    near(peak-start.y,312,3);
    near(p.alt-start.y,-32,3);
    near(p.forward.length(),1);
  }
});

test('reversing the order of a half roll and half loop changes the height of the exit',()=>{
  for(const split of [true,false]){
    const p=startPlane(),h=p.alt,nose=p.forward.clone();
    const halfRoll=()=>{fly(p,1.2,{roll:1});fly(p,.5);};
    if(split)halfRoll();
    fly(p,2.5,{y:1});fly(p,.6);
    if(!split)halfRoll();
    near(p.bank,0);
    near(nose.dot(p.forward),-1);
    near(p.alt-h,split?-355:312,3);
  }
});

test('simultaneous roll and pull fly a helix, differing from a straight axial roll',()=>{
  const p=startPlane(),start=pos(p);
  const axis=new T.Vector3(72,0,-150).normalize().applyQuaternion(p.pose);
  const local=p.pose.clone().invert();
  fly(p,1.1,{roll:1,y:1});
  const middle=pos(p).sub(start).applyQuaternion(local);
  assert.ok(middle.y>60);
  fly(p,1.1,{roll:1,y:1});
  assert.ok(Math.abs(p.alt-start.y)<10);
  assert.ok(pos(p).sub(start).normalize().dot(axis)>.99);
  assert.ok(middle.x>60);
});

test('braking overrides boost, pause freezes attitude, recovery holds heading and resumes manual control',()=>{
  const p=startPlane();
  fly(p,3,{boost:true});
  assert.ok(p.speed>330);
  fly(p,2,{boost:true,brake:true});
  assert.ok(p.speed<130);
  fly(p,.5,{x:1,roll:1,y:1});
  const pose=p.pose.clone(),hdg=p.hdg,point=pos(p);
  p.paused=true;
  levelFlight(p);
  fly(p,2,{roll:1});
  near(p.pose.angleTo(pose),0);
  near(pos(p).distanceTo(point),0);
  p.paused=false;
  levelFlight(p);
  fly(p,1);
  near(p.hdg,hdg);
  near(p.pitch,0);
  near(p.bank,0);
  fly(p,.2,{y:1});
  assert.ok(p.pitch>.1);
});

test('no automatic pull-up, and a stopped flight remains frozen until restart',()=>{
  const p=startPlane();
  fly(p,1.25,{y:-1},120);
  let warned=false;
  for(let i=0;i<400&&!p.stop;i++){
    advanceFlight(p,1/30,{},elevation);
    warned ||= p.alert&&!p.stop;
  }
  assert.ok(warned);
  assert.equal(p.stop,'触地');
  const end=pos(p);
  advanceFlight(p,1,{y:1},elevation);
  near(end.distanceTo(pos(p)),0);
  assert.equal(startPlane().stop,'');
});

test('boost widens a loop and the chase still clears vertical without a jump',()=>{
  const p=startPlane();
  fly(p,3,{boost:true});
  const start=p.alt;
  let peak=start;
  for(let i=0;i<193;i++){
    const last=p.chase.clone();
    advanceFlight(p,1/30,{boost:true,y:1},elevation);
    assert.ok(last.angleTo(p.chase)<.05);
    peak=Math.max(peak,p.alt);
  }
  assert.equal(p.stop,'');
  near(peak-start,632,5);
  near(p.alt-start,-44,4);
});

test('short steering taps lean gently, hard turns bank further, tighten and cost speed',()=>{
  for(const x of [-1,1]){
    const p=startPlane(),hard=startPlane();
    const start=p.forward.clone();
    fly(p,.1,{x});
    assert.ok(x*p.bank>0&&x*p.bank<.3);
    fly(p,.9,{x});
    near(p.bank*x,Math.PI*52/180,.02);
    near(p.alt,hard.alt);
    fly(hard,1,{x,y:1});
    assert.ok(hard.bank*x>1.35&&hard.bank*x<Math.PI/2);
    assert.ok(start.angleTo(hard.forward)>2*start.angleTo(p.forward));
    assert.ok(hard.speed+10<p.speed&&hard.load>1);
    fly(hard,3,{x,y:1});
    assert.ok(hard.bank*x<Math.PI/2);
    fly(hard,1.5);
    near(hard.bank,0,.025);
    assert.ok(hard.load<.01&&hard.speed>210);
  }
});

test('releasing steering keeps the bank set by manual roll',()=>{
  const p=startPlane();
  fly(p,.3,{roll:-1});
  fly(p,.5);
  near(p.bank,-Math.PI/4);
  fly(p,.7,{x:1});
  assert.ok(p.bank>0);
  fly(p,1.5);
  near(p.bank,-Math.PI/4,.01);
});

test('assisted roll stops only near a quarter-turn and never catches a held roll',()=>{
  for(const sign of [-1,1]){
    for(const quarter of [1,2,3,4]){
      const p=startPlane();
      const target=p.pose.clone().multiply(new T.Quaternion()
        .setFromAxisAngle(new T.Vector3(0,0,-1),sign*quarter*Math.PI/2));
      fly(p,quarter*.6+.05,{roll:sign},120);
      const gap=p.pose.angleTo(target);
      assert.ok(gap>.02&&gap<.1);
      fly(p,.5);
      near(p.pose.angleTo(target),0);
    }
    const flight=startPlane();
    fly(flight,.7,{roll:sign},120);
    fly(flight,.5);
    near(flight.bank,sign*105*Math.PI/180);
  }
});

test('climbing spends speed and diving gains it even under continuous boost',()=>{
  for(const boost of [false,true]){
    const up=startPlane(),down=startPlane();
    for(const p of [up,down])fly(p,4,{boost});
    const speed=up.speed;
    fly(up,.8,{boost,y:1});fly(down,.8,{boost,y:-1});
    for(const p of [up,down])fly(p,1,{boost});
    assert.ok(up.speed<speed-10&&down.speed>speed+8);
    assert.ok(down.rush>up.rush);
    assert.ok(up.alt-down.alt>400);
  }
});

test('chase follows a fraction of roll and widens on fast low passes',()=>{
  const p=startPlane(),jet=new T.Object3D(),camera=new T.PerspectiveCamera(55,1.6);
  fly(p,.5,{roll:1});
  assert.ok(p.bankLag>.08&&p.bankLag<.15);
  fly(p,1);
  near(p.bankLag,0);
  fly(p,4,{boost:true});
  flightCamera(p,jet,camera);
  const high=camera.fov;
  assert.ok(high>60);
  advanceFlight(p,1,{boost:true},()=>p.alt-55);
  flightCamera(p,jet,camera);
  assert.ok(camera.fov>high+5);
});

test('alternating steering reverses bank, and a climbing reversal can be flown with roll and pull alone',()=>{
  for(const sign of [-1,1]){
    const turns=startPlane();
    for(const x of [sign,-sign,sign]){
      fly(turns,.8,{x});
      assert.ok(x*turns.bank>.75);
      near(turns.alt,3900);
    }
    const p=startPlane(),start=p.forward.clone(),h=p.alt;
    fly(p,.8,{y:1});
    fly(p,.6,{roll:sign});
    fly(p,.25,{},120);
    assert.ok(p.alt>h+190);
    fly(p,2.5,{y:1});
    assert.ok(p.pitch<-.9);
    fly(p,.6,{roll:-sign});
    fly(p,.25,{},120);
    fly(p,.8,{y:1});
    fly(p,.6);
    assert.ok(p.forward.dot(start)<-.995);
    near(p.bank,0,.02);
    near(p.pitch,0,.03);
  }
});

test('free flight uses each preview location and preserves its airspace on restart',()=>{
  const valley=readFileSync(new URL('../preview/assets/alps.bin',import.meta.url));
  const {elevation:valleyHeight}=landscape(new T.Scene(),
    new Uint16Array(valley.buffer,valley.byteOffset,valley.length/2),
    {...textures,region:null},new T.Vector3());
  for(const [map,height,x,z,heading,range] of [
    ['matterhorn',elevation,4550,-3200,211,44000],
    ['placemoulin',elevation,-13060,9500,51,44000],
    ['lauterbrunnen',valleyHeight,240,-2750,185,7600]
  ]){
    const p=launchFree(height,map);
    assert.deepEqual([p.x,p.z,p.heading,p.range],[x,z,heading,range]);
    assert.ok(p.agl>=1050);
    const initial=pos(p);
    advanceFlight(p,1,{roll:1},height);
    assert.equal(p.stop,'');
    assert.ok(pos(p).distanceTo(initial)>210);
    const restarted=launchFree(height,map);
    assert.ok(pos(restarted).equals(initial));
    assert.equal(restarted.range,range);
    near(restarted.bank,0);
  }
});
