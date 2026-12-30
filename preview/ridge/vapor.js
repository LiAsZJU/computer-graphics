import {BufferGeometry, Float32BufferAttribute, Mesh, ShaderMaterial, MathUtils} from 'three';
import {trails} from './trails.js';

// Soft overlapping wisps sweep aft over the leading edges. All particles
// share one draw call. Phase follows simulation time, including on pause.
function wingMist(){
  const geometry=new BufferGeometry();
  const centers=[],uv=[],params=[],indices=[];
  for(const side of [-1,1]){
    for(let i=0;i<72;i++){
      const x=1.25+4.92*((i+.5)/72);
      const phase=(i*.618034+side*.17)%1;
      const size=.66+.68*Math.sin(i*2.79)**2;
      const j=centers.length/3;
      for(const [u,v] of [[-1,-1],[1,-1],[1,1],[-1,1]]){
        centers.push(x*side,.32+.17*Math.sin(i*1.47),x*1.04-3.94);
        uv.push(u,v);
        params.push(phase,size);
      }
      indices.push(j,j+1,j+2,j,j+2,j+3);
    }
  }
  geometry.setAttribute('position',new Float32BufferAttribute(centers,3));
  geometry.setAttribute('uv',new Float32BufferAttribute(uv,2));
  geometry.setAttribute('drift',new Float32BufferAttribute(params,2));
  geometry.setIndex(indices);
  const material=new ShaderMaterial({
    transparent:true,depthWrite:false,
    uniforms:{clock:{value:0},density:{value:0},side:{value:1}},
    vertexShader:`
      uniform float clock, density, side;
      attribute vec2 drift;
      varying vec2 disc;
      varying float alpha;
      void main(){
        float t=fract(clock*2.4+drift.x);
        float spread=sin(3.14159*t);
        vec3 center=position;
        center.y=side*(center.y+t*.38);
        center.x+=sign(center.x)*t*.48;
        center.z+=t*(8.4-.58*abs(center.x));
        vec4 point=modelViewMatrix*vec4(center,1.);
        point.xy+=uv*drift.y*(.5+.65*t)*(.65+.45*density);
        disc=uv;
        alpha=.32*density*spread*(1.-.45*t);
        gl_Position=projectionMatrix*point;
      }`,
    fragmentShader:`
      varying vec2 disc;
      varying float alpha;
      void main(){
        float falloff=max(0.,1.-dot(disc,disc));
        gl_FragColor=vec4(.94,.98,1.,alpha*falloff*falloff);
      }`
  });
  const mesh=new Mesh(geometry,material);
  mesh.frustumCulled=false;
  mesh.visible=false;
  return mesh;
}

export function vapor(scene){
  const mist=wingMist(),trace=trails(scene);
  scene.add(mist);
  function draw(p){
    const density=p?MathUtils.smoothstep(p.load,.5,1.15):0;
    mist.visible=!!p&&p.view===0&&density>.005;
    if(!p||p.view!==0)trace(null);
    else trace(p);
    if(!mist.visible)return;
    mist.position.set(p.x,p.alt,p.z);
    mist.quaternion.copy(p.pose);
    const {uniforms}=mist.material;
    uniforms.clock.value=p.clock;
    uniforms.density.value=density;
    uniforms.side.value=p.pull<-.1?-1:1;
  }
  return draw;
}
