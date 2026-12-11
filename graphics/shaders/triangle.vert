#version 450
// SPDX-License-Identifier: MIT
layout(location=0) out vec3 colour;
void main() {
    vec2 positions[3]=vec2[](vec2(-0.8,-0.8),vec2(0.8,-0.8),vec2(0.0,0.8));
    vec3 colours[3]=vec3[](vec3(1,0,0),vec3(0,1,0),vec3(0,0,1));
    gl_Position=vec4(positions[gl_VertexIndex],0,1);
    colour=colours[gl_VertexIndex];
}
