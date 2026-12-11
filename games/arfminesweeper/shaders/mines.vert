// SPDX-License-Identifier: GPL-3.0-or-later
#version 450
void main() {
 vec2 positions[4]=vec2[](vec2(-1,-1),vec2(1,-1),vec2(-1,1),vec2(1,1));
 gl_Position=vec4(positions[gl_VertexIndex],0,1);
}
