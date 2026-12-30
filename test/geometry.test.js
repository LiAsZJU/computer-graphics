import test from 'node:test';
import assert from 'node:assert/strict';
import * as T from 'three';
import {crossing,terrainHit} from '../preview/ridge/collision.js';
import {ringGeometry,singleHoop} from '../preview/ridge/hoop.js';

const point = (x,y=0,z=0)=>({x,y,z});
const hoop = {center:point(0),normal:point(1),radius:5};

test('high speed, boundary hit, missed opening and reverse flight', () => {
  assert.deepEqual(crossing(point(-100), point(300), hoop), { t: .25, inside: true });
  assert.ok(crossing(point(-1, 3, 4), point(1, 3, 4), hoop).inside);
  assert.equal(crossing(point(-1, 3, 4.1), point(1, 3, 4.1), hoop).inside, false);
  assert.equal(crossing(point(1), point(-1), hoop), null);
  assert.equal(crossing(point(-1), point(-1, 5), hoop), null);
  assert.equal(crossing(point(-1), point(0), hoop).t, 1);
  assert.equal(crossing(point(0), point(1), hoop), null);
});

test('terrain sweep catches a ridge between two safe endpoints',()=>{
  const height=x=>15-2*Math.abs(x);
  assert.ok(terrainHit(point(-10,10),point(10,10),height)<.5);
  assert.equal(terrainHit(point(-10,20),point(10,20),height),Infinity);
});

test('ring mesh is indexed, closed and has the unit inner radius used by collision', () => {
  const mesh = ringGeometry();
  const attr = mesh.getAttribute('position');
  let inner = Infinity;
  for (let i = 0; i < attr.count; i++) {
    inner = Math.min(inner, Math.hypot(attr.getX(i), attr.getY(i)));
  }
  assert.ok(Math.abs(inner - 1) < 1e-6);
  assert.equal(mesh.index.count, 96*12*6);
  assert.ok(mesh.index.array.every(index => index < attr.count));
  const vertex = i => new T.Vector3().fromBufferAttribute(attr, i);
  for (let j = 0; j <= 12; j++) assert.ok(vertex(j).distanceTo(vertex(96*13+j)) < 1e-6);
});


test('a tilted hoop places its visible inner edge on the scoring plane',()=>{
  const hoop=singleHoop();
  const center=new T.Vector3(11,400,-70), radius=116;
  const normal=new T.Vector3(-1,3,2).normalize();
  const frame=new T.Quaternion().setFromUnitVectors(new T.Vector3(0,0,-1),normal);
  const gate={center,normal,frame,radius,kind:'knife'};
  hoop.update(gate,-Math.PI/2,0,null,null);
  const mesh=hoop.root.children[0];
  const vertex=new T.Vector3();
  for(let i=0;i<96;i++){
    vertex.fromBufferAttribute(mesh.geometry.attributes.position,13*i+6);
    mesh.localToWorld(vertex);
    const radial=vertex.sub(center);
    assert.ok(Math.abs(radial.dot(normal))<1e-5);
    assert.ok(Math.abs(radial.length()-radius)<1e-5);
    for(const scale of [.999,1.001]){
      const at=center.clone().addScaledVector(radial,scale);
      const hit=crossing(at.clone().sub(normal),at.clone().add(normal),gate);
      assert.equal(hit.inside,scale<1);
    }
  }
});
