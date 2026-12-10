// OpenGL ES 3.0 GLSL shaderlari (manba ichida, asset fayllari kerak emas).
#pragma once

// ---------------- Zarrachalar (GL_POINTS + additive glow) ----------------
static const char* kParticleVS = R"GLSL(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in float aSpeed;
uniform mat4 uViewProj;
uniform float uPointScale;
uniform float uTime;
out float vSpeed;
out float vFade;
void main() {
    vec4 clip = uViewProj * vec4(aPos, 1.0);
    gl_Position = clip;
    float w = max(clip.w, 0.05);
    gl_PointSize = clamp(uPointScale / w, 1.0, 14.0);
    vSpeed = aSpeed;
    vFade = clamp(1.6 - w * 0.022, 0.15, 1.0);
}
)GLSL";

static const char* kParticleFS = R"GLSL(#version 300 es
precision mediump float;
in float vSpeed;
in float vFade;
uniform vec3 uCold;
uniform vec3 uHot;
out vec4 outColor;
void main() {
    vec2 d = gl_PointCoord * 2.0 - 1.0;
    float r2 = dot(d, d);
    if (r2 > 1.0) discard;
    float core = exp(-r2 * 4.5);
    float halo = (1.0 - r2) * 0.35;
    float a = (core + halo) * vFade;
    float t = clamp(vSpeed * 0.045, 0.0, 1.0);
    vec3 col = mix(uCold, uHot, t) + vec3(0.25) * core * t;
    outColor = vec4(col * a, a);
}
)GLSL";

// ---------------- 3D kublar (instanced, kvaternion rotatsiya) ----------------
static const char* kCubeVS = R"GLSL(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 iPosScale;
layout(location = 3) in vec4 iQuat;
layout(location = 4) in vec4 iColor;
uniform mat4 uViewProj;
out vec3 vNormal;
out vec3 vWorld;
out vec3 vColor;
out float vPulse;
vec3 qrot(vec4 q, vec3 v) {
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}
void main() {
    vec3 world = qrot(iQuat, aPos * iPosScale.w) + iPosScale.xyz;
    vNormal = qrot(iQuat, aNormal);
    vWorld = world;
    vColor = iColor.rgb;
    vPulse = iColor.a;
    gl_Position = uViewProj * vec4(world, 1.0);
}
)GLSL";

static const char* kCubeFS = R"GLSL(#version 300 es
precision highp float;
in vec3 vNormal;
in vec3 vWorld;
in vec3 vColor;
in float vPulse;
uniform vec3 uCamPos;
uniform vec3 uLightDir;
uniform vec3 uTouch;
uniform float uTouchActive;
out vec4 outColor;
void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCamPos - vWorld);
    vec3 L = normalize(uLightDir);
    float diff = max(dot(N, L), 0.0);
    float back = max(dot(N, -L), 0.0) * 0.25;
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(N, H), 0.0), 42.0);
    float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
    vec3 col = vColor * (0.16 + 0.9 * diff + back)
             + vec3(0.85, 0.92, 1.0) * spec * 0.7
             + vColor * rim * 0.9;
    float d = length(vWorld - uTouch);
    col += vColor * uTouchActive * vPulse * exp(-d * 0.28) * 2.2;
    col += vColor * vPulse * 0.12;
    outColor = vec4(col, 1.0);
}
)GLSL";

// ---------------- Chegara / pol to'ri (GL_LINES) ----------------
static const char* kLineVS = R"GLSL(#version 300 es
layout(location = 0) in vec3 aPos;
uniform mat4 uViewProj;
void main() {
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)GLSL";

static const char* kLineFS = R"GLSL(#version 300 es
precision mediump float;
uniform vec4 uColor;
out vec4 outColor;
void main() {
    outColor = uColor;
}
)GLSL";
