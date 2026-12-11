// SPDX-License-Identifier: MIT
// Projective depth comparison and PCF adapted from Sascha Willems' sample.
#version 450
layout(binding=0) uniform Globals {mat4 view;mat4 light;vec4 lightPos;vec4 eye;vec4 settings;} u;
layout(binding=1) uniform sampler2D diffuseMap;
layout(binding=2) uniform sampler2D shadowMap;
layout(push_constant) uniform Object {mat4 model;vec4 tint;vec4 params;} o;
layout(location=0) in vec3 normal;
layout(location=1) in vec2 uv;
layout(location=2) in vec3 world;
layout(location=3) in vec4 shadow;
layout(location=0) out vec4 color;
float compareDepth(vec3 p,vec2 offset){return p.z-0.0012<=texture(shadowMap,p.xy+offset).r?1.0:0.0;}
float visibility(){
    vec3 p=shadow.xyz/shadow.w;p.xy=p.xy*.5+.5;
    if(u.settings.x<.5||p.z<0||p.z>1||any(lessThan(p.xy,vec2(0)))||any(greaterThan(p.xy,vec2(1))))return 1;
    vec2 d=1.25/vec2(textureSize(shadowMap,0));
    return .25*(compareDepth(p,vec2(-d.x,-d.y))+compareDepth(p,vec2(d.x,-d.y))+compareDepth(p,vec2(-d.x,d.y))+compareDepth(p,vec2(d.x,d.y)));
}
void main(){
    if(o.params.z>1.5){color=o.tint;return;}
    if(o.params.z>.5){color=texture(diffuseMap,uv)*o.tint;return;}
    vec3 n=normalize(normal),l=normalize(u.lightPos.xyz-world),v=normalize(u.eye.xyz-world);
    float light=max(dot(n,l),0),vis=visibility();
    vec3 tex=texture(diffuseMap,uv).rgb;
    vec3 base=tex*o.tint.rgb;
    vec3 ambient=mix(vec3(.08,.14,.18),vec3(.34,.39,.37),n.y*.5+.5);
    float h=max(dot(n,normalize(l+v)),0);h*=h;h*=h;h*=h;h*=h;
    vec3 lit=base*(ambient+vec3(1.05,.94,.74)*light*vis)+vec3(1,.85,.6)*h*vis*o.params.y;
    float fog=clamp((length(u.eye.xyz-world)-16)/35,0,.65);
    color=vec4(mix(lit,vec3(.045,.075,.105),fog),1);
}
