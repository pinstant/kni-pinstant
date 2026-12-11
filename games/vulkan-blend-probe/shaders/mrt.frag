#version 450
layout(location=0) out vec4 target0;
layout(location=1) out vec4 target1;
void main() {
    target0=vec4(0.25,0.125,0.0625,0.5);
    target1=target0;
}
