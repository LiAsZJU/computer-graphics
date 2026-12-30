import * as T from 'three';

// Unit inner radius, XY plane. Duplicate the seam so UVs interpolate from 0 to 1.
export function ringGeometry(segments = 96, sides = 12) {
  const positions = [], uv = [], indices = [];
  for (let i = 0; i <= segments; i++) {
    const u = i / segments, a = u * Math.PI * 2;
    for (let j = 0; j <= sides; j++) {
      const v = j / sides, b = v * Math.PI * 2;
      const r = 1.04 + .04 * Math.cos(b);
      positions.push(r * Math.cos(a), r * Math.sin(a), .04 * Math.sin(b));
      uv.push(u, v);
      if (i < segments && j < sides) {
        const k = i * (sides+1) + j, next = k + sides+1;
        indices.push(k, next, k+1, k+1, next, next+1);
      }
    }
  }
  const geometry = new T.BufferGeometry();
  geometry.setAttribute('position', new T.Float32BufferAttribute(positions, 3));
  geometry.setAttribute('uv', new T.Float32BufferAttribute(uv, 2));
  geometry.setIndex(indices);
  return geometry;
}

const colors={open:0x42fff2,knife:0xffab38,flat:0x97ff74,invert:0xff629e,roll:0xb791ff,finish:0xffffff};

// One reusable hoop. The rim marks the actual pass radius, the fine
// dashed circle the bullseye. The short tail distinguishes inverted flight.
const vertexShader=`
  varying vec2 tex;
  void main(){
    tex=uv;
    gl_Position=projectionMatrix*modelViewMatrix*vec4(position,1.);
  }`;
const solid=`
  varying vec2 tex;
  uniform vec3 tint;
  uniform float finish,clock;
  void main(){
    float panel=fract(tex.x*24.);
    float rail=abs(cos(tex.y*6.2831853));
    vec3 color=mix(tint,vec3(1.),.34*pow(fract(4.*tex.x-clock*.75),3.));
    if(panel<.07 || rail>.78)color=vec3(.004,.015,.04);
    if(panel>.08 && panel<.18 && rail<.77)color=vec3(1.);
    if(finish>.5)color=mix(vec3(.004,.01,.02),vec3(1.),mod(floor(tex.x*36.)+step(.75,tex.y),2.));
    gl_FragColor=vec4(color,1.);
    #include <colorspace_fragment>
  }`;
const markers=`
  varying vec2 tex;
  uniform vec3 tint;
  uniform float wings,spin,clock;
  uniform vec2 aim;
  void main(){
    vec2 p=(tex-.5)*2.8;
    float a=atan(p.y,p.x)/6.2831853;
    float r=length(p);
    float halo=exp(-abs(r-1.04)*16.)*.58;
    float guide=abs(fract(a*4.+.5)-.5);
    float rail=(1.-smoothstep(.009,.018,abs(r-1.16)))*step(.1,guide);
    float bulls=(1.-smoothstep(.006,.018,abs(r-.35)))*step(.33,fract(a*16.));
    float arrow=step(abs(r-.90-guide*1.3),.046)*step(guide,.091);
    float blade=step(abs(p.y),.045)*step(.44,abs(p.x))*step(abs(p.x),.98);
    float tail=step(abs(p.x),.058)*step(.47,p.y)*step(p.y,.81);
    float mark=wings*max(blade,tail);
    float swirl=spin*step(abs(r-.78),.036)*step(.42,fract(3.*a+clock));
    float opacity=halo+rail+bulls*.67+arrow+mark+swirl;
    vec3 color=mix(tint,vec3(1.),clamp(arrow*.88+mark*.60+bulls,0.,1.));
    float point=length(p-aim);
    float dotSize=clamp(fwidth(p.x)*3.2,.024,.10);
    float mask=1.-smoothstep(dotSize*1.35,dotSize*1.65,point);
    vec3 pin=mix(vec3(1.),vec3(.002,.01,.023),smoothstep(.74,1.,point/dotSize));
    gl_FragColor=vec4(mix(color,pin,mask),max(mask,min(opacity,1.)));
    #include <colorspace_fragment>
  }`;

export function singleHoop(){
  const root=new T.Group();
  const uniforms={aim:{value:new T.Vector2()},tint:{value:new T.Color()},finish:{value:0},clock:{value:0},wings:{value:0},spin:{value:0}};
  const hoop=new T.Mesh(ringGeometry(),new T.ShaderMaterial({uniforms,vertexShader,fragmentShader:solid}));
  const overlay=new T.Mesh(new T.PlaneGeometry(2.8,2.8),new T.ShaderMaterial({
    uniforms,vertexShader,fragmentShader:markers,transparent:true,depthWrite:false,side:T.DoubleSide,forceSinglePass:true
  }));
  root.add(hoop,overlay);
  return {root,update(g,angle,clock,x,y){
    root.position.copy(g.center);
    root.scale.setScalar(g.radius);
    root.quaternion.copy(g.frame);
    root.rotateZ(angle);
    const u=Math.cos(angle)*x+Math.sin(angle)*y;
    const v=Math.cos(angle)*y-Math.sin(angle)*x;
    if(x===null)uniforms.aim.value.set(2,2);
    else uniforms.aim.value.set(u,v).multiplyScalar(1/g.radius).clampLength(0,1.26);
    uniforms.tint.value.setHex(colors[g.kind]);
    uniforms.clock.value=clock;
    uniforms.finish.value=Number(g.kind==='finish');
    uniforms.wings.value=Number(['knife','flat','invert'].includes(g.kind));
    uniforms.spin.value=Number(g.kind==='roll');
  }};
}
