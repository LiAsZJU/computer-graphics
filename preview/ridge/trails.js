import * as T from 'three';

const vertex = `
  varying vec2 tex;
  void main(){
    tex=uv;
    gl_Position=projectionMatrix*modelViewMatrix*vec4(position,1.);
  }`;
function shader(fragment,uniforms={}) {
  return new T.ShaderMaterial({
    uniforms, vertexShader:vertex, fragmentShader:fragment,
    transparent:true, depthWrite:false, side:T.DoubleSide, forceSinglePass:true
  });
}

export function trails(scene) {
  // World-space ribbons follow both actual wingtips, also during rolls.
  const count=84, paths=[];
  const material = shader(`
    varying vec2 tex;
    void main(){
      float d=abs(tex.x-.5)*2.;
      gl_FragColor=vec4(mix(vec3(.24,.83,1.),vec3(1.),1.-d),
        pow(1.-d,2.)*pow(1.-tex.y,1.4)*.88);
    }`);
  const tip=new T.Vector3();
  for(const side of [-1,1]){
    const geo=new T.BufferGeometry();
    const coords=new T.BufferAttribute(new Float32Array(count*6),3).setUsage(T.DynamicDrawUsage);
    const indices=[],uv=[];
    for(let i=0;i<count;i++){
      const j=2*i;
      uv.push(0,i/(count-1),1,i/(count-1));
      if(i)indices.push(j-2,j-1,j,j,j-1,j+1);
    }
    geo.setIndex(indices);
    geo.setAttribute('position',coords);
    geo.setAttribute('uv',new T.Float32BufferAttribute(uv,2));
    const mesh = new T.Mesh(geo,material);
    mesh.frustumCulled=false;
    mesh.visible=false;
    scene.add(mesh);
    paths.push({mesh,coords,side});
  }
  let size=0,last=-1;
  return p=>{
    if (!p) { size=0;last=-1; }
    const sample=p && p.clock-last>=1/90;
    if (sample) {size=Math.min(count,size+1);last=p.clock;}
    for (const {mesh,coords,side} of paths) {
      mesh.visible=!!p && p.view!==1;
      if(!sample)continue;
      coords.array.copyWithin(6,0,coords.array.length-6);
      const vortex=T.MathUtils.smoothstep(p.load,.28,1.15);
      const width=.045+.075*p.boost+vortex*(.76+.14*Math.sin(37*p.clock+side));
      const phase=p.clock*24+side;
      for(let j=0;j<2;j++){
        tip.set(6.7*side+(2*j-1)*width+.13*vortex*Math.cos(phase),.16*vortex*Math.sin(phase),3)
          .applyQuaternion(p.pose);
        coords.setXYZ(j,p.x+tip.x,p.alt+tip.y,p.z+tip.z);
      }
      coords.needsUpdate=true;
      mesh.geometry.setDrawRange(0,6*(size-1));
    }
  };
}
