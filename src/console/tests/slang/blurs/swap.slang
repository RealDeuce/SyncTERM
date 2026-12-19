#version 450
#pragma parameter GAIN "Channel gain" 0.5 0.0 1.0 0.25
layout(std140, set = 0, binding = 0) uniform UBO { mat4 MVP; float GAIN; } global;
#pragma stage vertex
layout(location = 0) in vec4 Position;
layout(location = 1) in vec2 TexCoord;
layout(location = 0) out vec2 uv;
void main() {
    gl_Position = global.MVP * Position;
    uv = TexCoord;
}
#pragma stage fragment
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 2) uniform sampler2D Source;
layout(set = 0, binding = 3) uniform sampler2D TestMask;
#include "../include/swap.inc"
void main() {
    FragColor = swapChannels(texture(Source, uv)) * texture(TestMask, uv) * vec4(vec3(global.GAIN), 1.0);
}
