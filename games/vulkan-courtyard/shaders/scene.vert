// SPDX-License-Identifier: MIT
// Adapted from Sascha Willems' shadowmapping sample; see NOTICE.
#version 450
layout(location=0) in vec3 inPos;
layout(location=1) in vec3 inNormal;
layout(location=2) in vec2 inUV;
layout(binding=0) uniform Globals {mat4 view;mat4 light;vec4 lightPos;vec4 eye;vec4 settings;} u;
layout(push_constant) uniform Object {mat4 model;vec4 tint;vec4 params;} o;
layout(location=0) out vec3 normal;
layout(location=1) out vec2 uv;
layout(location=2) out vec3 world;
layout(location=3) out vec4 shadow;
void main(){
    if(o.params.z>.5){gl_Position=vec4(inPos.xy,0,1);world=vec3(0);normal=vec3(0,1,0);uv=inUV;shadow=vec4(0);return;}
    vec4 p=o.model*vec4(inPos,1);
    gl_Position=u.view*p;world=p.xyz;normal=mat3(o.model)*inNormal;uv=inUV*o.params.x;
    shadow=u.light*p;
}
