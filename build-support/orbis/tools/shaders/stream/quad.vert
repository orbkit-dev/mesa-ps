#version 450
layout(location = 0) in vec4 pos;
layout(location = 0) out vec4 colour;
void main() { gl_Position = vec4(pos.xy, 0.0, 1.0); colour = vec4(pos.xy * 0.5 + 0.5, 1.0, 1.0); }
