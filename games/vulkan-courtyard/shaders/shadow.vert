// SPDX-License-Identifier: MIT. Adapted from Sascha Willems' offscreen.vert.
#version 450
layout(location=0) in vec3 inPos;
layout(binding=0) uniform Globals {mat4 view;mat4 light;vec4 lightPos;vec4 eye;vec4 settings;} u;
layout(push_constant) uniform Object {mat4 model;vec4 tint;vec4 params;} o;
void main(){gl_Position=u.light*o.model*vec4(inPos,1);}
