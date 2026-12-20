#version 450
// Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
// Monochrome CRT. One complete progressive raster per frame at every size.

#pragma parameter AMBER "Phosphor (green to amber)" 0.0 0.0 1.0 0.05
#pragma parameter ST_WARP_X "Horizontal curvature" 0.032 0.0 0.125 0.005
#pragma parameter ST_WARP_Y "Vertical curvature" 0.044 0.0 0.125 0.005
#pragma parameter BEAM "Beam softness" 0.25 0.0 1.0 0.05
#pragma parameter SCAN "Scanline depth" 0.56 0.0 1.0 0.05
#pragma parameter GLOW "Phosphor glow" 0.48 0.0 1.0 0.05
#pragma parameter DECAY "Afterglow" 0.32 0.0 0.9 0.05
#pragma parameter SHADE "Edge darkening" 0.32 0.0 0.8 0.05
#pragma parameter GRAIN "Signal noise" 0.028 0.0 0.20 0.005
#pragma parameter FLICKER "Flicker" 0.0 0.0 0.2 0.01
#pragma parameter ROLL "Rolling band" 0.05 0.0 0.4 0.01

layout(push_constant) uniform Push {
    float AMBER;
    float ST_WARP_X;
    float ST_WARP_Y;
    float BEAM;
    float SCAN;
    float GLOW;
    float DECAY;
    float SHADE;
    float GRAIN;
    float FLICKER;
    float ROLL;
} params;

layout(std140, set = 0, binding = 0) uniform UBO {
    mat4 MVP;
    vec4 SourceSize;
    vec4 OutputSize;
    uint FrameCount;
} global;

#pragma stage vertex
layout(location = 0) in vec4 Position;
layout(location = 1) in vec2 TexCoord;
layout(location = 0) out vec2 uv;

void main()
{
    gl_Position = global.MVP * Position;
    uv = TexCoord;
}

#pragma stage fragment
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 2) uniform sampler2D Source;
layout(set = 0, binding = 3) uniform sampler2D OriginalHistory1;
layout(set = 0, binding = 4) uniform sampler2D OriginalHistory2;

const vec3 luma = vec3(0.299, 0.587, 0.114);

float drive(vec2 p)
{
    return dot(texture(Source, p).rgb, luma);
}

float surround(vec2 p, vec2 offset)
{
    vec2 other = vec2(-offset.y, offset.x);
    vec2 a = offset * global.SourceSize.zw;
    vec2 b = other * global.SourceSize.zw;
    return 0.25 * (drive(p + a) + drive(p - a) + drive(p + b) + drive(p - b));
}

void main()
{
    vec2 v = 2.0 * uv - 1.0;
    v *= 1.0 + vec2(params.ST_WARP_X, params.ST_WARP_Y) * v.yx * v.yx;
    vec2 p = 0.5 + 0.5 * v;
    if (max(abs(v.x), abs(v.y)) > 1.0) {
        FragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    // Keep the core of the beam sharp. Nearby lit phosphor scatters
    // through the glass over a wider area than the focused spot.
    vec2 texel = global.SourceSize.zw;
    vec2 cell = p * global.SourceSize.xy;
    vec2 focus = floor(cell) + smoothstep(vec2(0.12), vec2(0.88), fract(cell));
    float core = drive(focus * texel);
    float nearLight = surround(p, vec2(1.25, 0.0));
    float halo = 0.46 * nearLight + 0.32 * surround(p, vec2(1.65, 1.65))
               + 0.22 * surround(p, vec2(3.45, 0.65));
    float beam = mix(core, nearLight, params.BEAM * 0.60);

    // Recently extinguished strokes fade without leaving a permanent image.
    if (global.FrameCount > 0u && params.DECAY > 0.0) {
        float last = dot(texture(OriginalHistory1, p).rgb, luma);
        if (global.FrameCount > 1u)
            last = max(last, params.DECAY * dot(texture(OriginalHistory2, p).rgb, luma));
        beam = max(beam, params.DECAY * last);
    }

    // Fade unresolved line detail at small output sizes to avoid beating
    // against the display raster. Never alternate rows between frames.
    float scale = global.OutputSize.y * texel.y;
    float scan = params.SCAN * smoothstep(1.0, 2.55, scale);
    float stripe = 0.5 + 0.5 * cos(6.2831853 * cell.y);
    float power = 1.17 * beam * (1.0 - scan * stripe) + params.GLOW * halo * (1.0 - 0.80 * beam);

    float t = float(global.FrameCount % 3600u);
    float noise = fract(52.982 * fract(dot(gl_FragCoord.xy, vec2(0.06711, 0.005837)) + t * 0.013));
    float band = fract(p.y - t / 180.0) - 0.5;
    power *= 1.0 + params.ROLL * exp(-band * band * 80.0) + params.FLICKER * sin(t * 2.15);
    power *= 1.0 - params.SHADE * 0.5 * dot(v, v);
    power = max(0.0, power + 0.023 + params.GRAIN * (noise - 0.5));

    // Saturated halos and a hot, paler centre on bright strokes.
    vec3 colour = mix(vec3(0.26, 1.0, 0.14), vec3(1.0, 0.55, 0.045), params.AMBER);
    vec3 hot = mix(vec3(0.29, 0.0, 0.23), vec3(0.0, 0.13, 0.16), params.AMBER);
    FragColor = vec4(power * colour + hot * pow(min(power, 1.0), 4.0), 1.0);
}
