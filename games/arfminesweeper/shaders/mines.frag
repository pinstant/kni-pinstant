// SPDX-License-Identifier: GPL-3.0-or-later
#version 450
#extension GL_GOOGLE_include_directive : require
layout(location=0) out vec4 color;
layout(set=0,binding=0,std430) readonly buffer Board {uint cell[];} board;
#include "font.glsl"
#include "text.glsl"
layout(push_constant) uniform Push {float width,height;uint size,state,cursor;int flags;uint seconds,paused;} pc;
float box(vec2 p,vec2 o,vec2 b,float r) {
 vec2 q=abs(p-o-b*.5)-b*.5+r;
 return 1.-smoothstep(-.65,.65,length(max(q,0.))+min(max(q.x,q.y),0.)-r);
}
float number(vec2 p,vec2 o,uint n,float s) {
 n=min(n,999u);float v=0.;
 for(int i=0;i<3;i++){uint divisor=i==0?100u:i==1?10u:1u; v=max(v,letter(p-o-vec2(float(i)*4.*s,0),48+int((n/divisor)%10u),s));}return v;
}
void main(){
 vec2 p=gl_FragCoord.xy;
 vec3 ink=vec3(.73,.82,.88),white=vec3(.92,.96,.96),mint=vec3(.20,.91,.70),gold=vec3(1.,.67,.20);
 vec3 c=mix(vec3(.025,.045,.075),vec3(.055,.10,.14),p.y/pc.height);
 c+=.012*sin(p.x*.006+p.y*.003);
 float panel=pc.width-320.;
 c=mix(c,vec3(.07,.12,.17),box(p,vec2(panel,128),vec2(272,pc.height-192.),18.));
 c=mix(c,mint,text0(p,vec2(48,40),6.));
 c=mix(c,ink,text1(p,vec2(50,85),2.));
 vec2 available=vec2(pc.width-376.,pc.height-192.);
 float tile=floor(min(available.x,available.y)/float(pc.size));
 vec2 origin=vec2(48,128)+(available-vec2(tile*float(pc.size)))*.5;
 float edge=tile*float(pc.size);
 c=mix(c,vec3(.10,.20,.25),box(p,origin-12.,vec2(edge+24.),16.));
 vec2 q=p-origin;ivec2 xy=ivec2(floor(q/tile));
 if(all(greaterThanEqual(q,vec2(0)))&&all(lessThan(q,vec2(edge)))){
  uint index=uint(xy.y)*pc.size+uint(xy.x),v=board.cell[index];
  bool clear=(v&4u)!=0u,flag=(v&2u)!=0u,mine=(v&1u)!=0u;
  vec2 local=mod(q,tile),center=vec2(tile*.5);
  float face=box(local,vec2(1.5),vec2(tile-3.),max(2.,tile*.10));
  vec3 covered=mix(vec3(.25,.40,.46),vec3(.16,.29,.35),local.y/tile);
  vec3 revealed=vec3(.82,.88,.86);
  c=mix(c,clear?revealed:covered,face);
  if(!clear)c=mix(c,vec3(.44,.61,.64),box(local,vec2(4,3),vec2(tile-8.,2),1.));
  if(index==pc.cursor){float outer=box(local,vec2(.5),vec2(tile-1.),4.);float inner=box(local,vec2(3.5),vec2(tile-7.),3.);c=mix(c,mint,outer-inner);}
  if(clear){
   uint n=(v>>8)&15u;
   vec3 colors[8]=vec3[](vec3(.05,.32,.65),vec3(.03,.40,.25),vec3(.75,.19,.14),vec3(.35,.19,.65),vec3(.53,.28,.08),vec3(.04,.40,.48),vec3(.22),vec3(.39));
   float s=max(1.,floor(tile/9.));
   if(n>0u)c=mix(c,colors[min(n,8u)-1u],letter(local-center+vec2(1.5,2.5)*s,48+int(n),s));
  } else if(mine&&pc.state==1u){
   vec2 d=abs(local-center)/tile;float shape=1.-smoothstep(.15,.18,length(d));shape=max(shape,float((d.x<.035&&d.y<.29)||(d.y<.035&&d.x<.29)));
   c=mix(c,vec3(1.,.31,.27),shape);c=mix(c,white,1.-smoothstep(.01,.04,length((local-center)/tile+vec2(.05,.06))));
  } else if(flag){
   vec2 d=(local-center)/tile;float pole=float(d.x>-.15&&d.x<-.10&&abs(d.y)<.27);
   float cloth=float(d.y>-.27&&d.y<.03&&d.x>-.1&&d.x<.25-(d.y+.27)*.55);
   c=mix(c,white,pole);c=mix(c,gold,cloth);
  }
  if(pc.paused!=0u)c=mix(c,vec3(.06,.12,.16),.93);
 }
 c=mix(c,ink,text2(p,vec2(panel+24.,153),2.));
 c=mix(c,pc.flags<0?gold:mint,number(p,vec2(panel+24.,178),uint(abs(pc.flags)),7.));
 c=mix(c,ink,text3(p,vec2(panel+24.,239),2.));
 c=mix(c,white,number(p,vec2(panel+24.,262),pc.seconds,5.));
 float difficulty=pc.size==9u?text4(p,vec2(panel+24.,316),3.):pc.size==16u?text5(p,vec2(panel+24.,316),3.):text6(p,vec2(panel+24.,316),3.);
 c=mix(c,gold,difficulty);
 c=mix(c,ink,text9(p,vec2(panel+24.,368),2.));
 c=mix(c,ink,text10(p,vec2(panel+24.,389),2.));
 c=mix(c,ink,text11(p,vec2(panel+24.,410),2.));
 c=mix(c,ink,text12(p,vec2(panel+24.,441),2.));
 c=mix(c,ink,text13(p,vec2(panel+24.,462),2.));
 c=mix(c,ink,text14(p,vec2(panel+24.,483),2.));
 c=mix(c,ink,text15(p,vec2(panel+24.,504),2.));
 c=mix(c,mint,text16(p,vec2(panel+24.,554),2.));
 c=mix(c,mint,text17(p,vec2(panel+24.,575),2.));
 if(pc.paused!=0u){vec2 o=origin+vec2(edge*.5-72.,edge*.5-15.);c=mix(c,mint,text18(p,o,6.));}
 float footer=pc.height-37.;
 if(pc.state==2u)c=mix(c,mint,text19(p,vec2(48,footer),4.));
 else if(pc.state==1u)c=mix(c,gold,text20(p,vec2(48,footer),4.));
 else {c=mix(c,ink,text7(p,vec2(48,footer),2.));c=mix(c,mint,text8(p,vec2(222,footer),2.));}
 color=vec4(c,1);
}
