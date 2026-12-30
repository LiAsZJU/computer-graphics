import test from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import * as T from 'three';
import {landscape} from '../preview/terrain.js';
import {advanceFlight} from '../preview/ridge/flight.js';
import {newRidge,advanceRidge} from '../preview/ridge/race.js';
import {gates,origin} from '../preview/ridge/route.js';

const data=readFileSync(new URL('../preview/assets/matterhorn/alps.bin',import.meta.url));
const textures=Object.fromEntries(['rock','cliff','meadow','region','aerial'].map(k=>[k,new T.Texture()]));
const scene=new T.Scene();
const {elevation,updateDetail}=landscape(scene,new Uint16Array(data.buffer,data.byteOffset,data.length/2),textures,new T.Vector3());

// Test pilot only. Durations in 30 Hz ticks. No waypoints, teleporting
// or orientation corrections. Hold boost throughout both flights.
const controls=[
  [96],[12,'<'],[60],[23,'>'],[65],[12,'<'],[272],[25,'>'],[210],
  [8,'u'],[95],[43,'>'],[258],[8,'d'],[180],[54,'<'],[55],
  [7,'u'],[176],[7,'d'],[90],[79,'>'],[220],[78,'<'],[240],
  [8,'d'],[179],[8,'u'],[224],[36,'e'],[30],[96,'u'],[204],
  [6,'u'],[137],[6,'d'],[96],[96,'u'],[20],[36,'q'],[110],
  [10,'d'],[225],[10,'u'],[60]
];
const rolls=[[294,18],[354,18],[414,18],[486,18],[1005,72],[1280,18],
  [1336,-18],[1942,72],[2184,36],[2280,36],[2645,72]];

test('ring rims and the straight sight lines between them clear the terrain',()=>{
  let previous=origin;
  for(const g of gates){
    for(let i=0;i<128;i++){
      const angle=i*Math.PI/64;
      const v=new T.Vector3(Math.cos(angle),Math.sin(angle),0)
        .multiplyScalar(g.radius*1.08).applyQuaternion(g.frame).add(g.center);
      assert.ok(v.y-elevation(v.x,v.z)>10,g.name);
      const sight=previous.clone().lerp(g.center,i/128);
      assert.ok(sight.y-elevation(sight.x,sight.z)>45,g.name);
    }
    assert.ok(previous.clone().sub(g.center).dot(g.normal)<0);
    previous=g.center;
  }
});

for(const extras of [false,true])test('full boost, no retries, identical motion without rings, extra rolls '+extras,()=>{
  const r=newRidge(elevation),bare=newRidge(elevation).plane;
  r.phase='running';
  let frame=0,prior=0;
  for(const [duration,keys=''] of controls)for(let i=0;i<duration;i++,frame++){
    const input={boost:true,x:Number(keys.includes('>'))-Number(keys.includes('<')),
      y:Number(keys.includes('u'))-Number(keys.includes('d')),
      roll:Number(keys.includes('e'))-Number(keys.includes('q'))};
    if(extras)for(const [at,n] of rolls)if(frame>=at&&frame<at+Math.abs(n))input.roll=Math.sign(n);
    advanceRidge(r,1/30,input,elevation);
    assert.equal(r.hits,0,'gate '+(r.index+1));
    if(r.phase==='won')break;
    advanceFlight(bare,1/30,input,elevation);
    const p=r.plane;
    assert.ok(p.pose.equals(bare.pose)&&p.x===bare.x&&p.alt===bare.alt&&p.z===bare.z&&p.speed===bare.speed);
    if(prior!==r.index&&!extras){
      const target=gates[r.index].center.clone().sub(r.previous).applyQuaternion(p.chase.clone().invert());
      assert.ok(target.z<0&&Math.abs(target.y/target.z)<.47&&Math.abs(target.x/target.z)<.7);
      prior=r.index;
    }
  }
  assert.deepEqual([r.phase,r.index,r.bonus],['won',60,extras?15:7]);
  assert.ok(r.elapsed>132&&r.elapsed<133);
  if(!extras)assert.equal(r.perfect,60);
  const score=r.score;
  advanceRidge(r,1,{},elevation);
  assert.equal(r.score,score);
});

test('hands off misses the bend, repeated retries cannot collect the same points',()=>{
  const r=newRidge(elevation);
  const id=r.plane;
  advanceRidge(r,1,{boost:true},elevation);
  assert.equal(r.elapsed,0);
  r.phase='running';
  for(let i=0;i<1000&&r.phase==='running';i++)advanceRidge(r,1/30,{boost:true},elevation);
  assert.equal(r.phase,'retry');
  const {index,score}=r;
  assert.ok(index>0);
  r.plane.paused=true;
  advanceRidge(r,3,{},elevation);
  assert.equal(r.phase,'retry');
  r.plane.paused=false;
  advanceRidge(r,1.3,{},elevation);
  assert.equal(r.phase,'running');
  assert.equal(r.plane,id);
  assert.ok(r.previous.equals(gates[index-1].center));
  for(let i=0;i<200&&r.phase==='running';i++)advanceRidge(r,1/30,{y:-1},elevation);
  assert.deepEqual([r.index,r.score,r.hits],[index,score,2]);
});

test('terrain LOD reduces triangles while retaining every boundary vertex',()=>{
  const tile=scene.children.find(m=>m.geometry?.attributes.position.count===97*97);
  const {geometry}=tile;
  const eye=geometry.boundingBox.getCenter(new T.Vector3());
  updateDetail(eye);
  assert.equal(geometry.index.count/3,18432);
  eye.y=geometry.boundingBox.max.y+3000;
  updateDetail(eye);
  assert.equal(tile.visible,true);
  assert.equal(geometry.index.count/3,5176);
  const used=new Set(geometry.index.array);
  for(let i=0;i<=96;i++){
    for(const index of [i,96*97+i,i*97,i*97+96])assert.ok(used.has(index));
  }
  eye.y+=16000;
  updateDetail(eye);
  assert.equal(tile.visible,false);
});
