// GpuParticles dvigateli: 50 000 zarracha + 16 ta 3D kub, OpenGL ES 3.0, JNI.
//
// Unumdorlik qarorlari:
//   * SoA (struct-of-arrays) xotira -> avto-vektorizatsiya (NEON), -O3 -ffast-math
//   * LUT trigonometriya (arzon oqim maydoni)
//   * Uniform spatial grid -> zarracha/kub to'qnashuvi O(N)
//   * Instanced kub chizish (1 draw call), zarrachalar 1 draw call
//   * Bitta dinamik VBO, VAO keshlangan holat
//   * Adaptiv sifat (kadr vaqtiga qarab zarrachalar soni)
#include <jni.h>
#include <android/log.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "math3d.h"
#include "shaders.h"

using namespace m3d;

#define TAG "GpuParticles"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

namespace {

constexpr int kMaxParticles = 50000;
constexpr int kCubeCount = 16;
constexpr int kMaxTouch = 5;
constexpr int kMaxEntries = kCubeCount * 27;
constexpr float kCell = 4.0f;
constexpr float kMaxSpeed = 42.0f;
constexpr float kFov = 0.95f;

// ---------------- Arzon trigonometriya (LUT + chiziqli interpolyatsiya) ----------------
constexpr int kLutSize = 4096;
float gSin[kLutSize + 1];
bool gLutReady = false;

void initLut() {
    if (gLutReady) return;
    const double twoPi = 6.283185307179586;
    for (int i = 0; i <= kLutSize; ++i) {
        gSin[i] = static_cast<float>(std::sin(static_cast<double>(i) * (twoPi / kLutSize)));
    }
    gLutReady = true;
}

inline float fsin(float x) {
    const float k = kLutSize / 6.28318530718f;
    float t = x * k;
    int i = static_cast<int>(t);
    float frac = t - static_cast<float>(i);
    int idx = i & (kLutSize - 1);
    return gSin[idx] + (gSin[idx + 1] - gSin[idx]) * frac;
}

// ---------------- Ma'lumot tuzilmalari ----------------
struct TouchPoint {
    bool active = false;
    int id = -1;
    float sign = 1.0f;
    Vec3 world{0.0f, 0.0f, 0.0f};
};

struct Cube {
    Vec3 pos{0, 0, 0};
    Vec3 vel{0, 0, 0};
    Vec3 home{0, 0, 0};
    Vec3 angVel{0, 0, 0};
    Vec3 spin0{0, 0, 0};
    Quat rot{0, 0, 0, 1};
    float scale = 1.0f;
    float r = 1, g = 1, b = 1, pulse = 0.5f;
    float boundR2 = 4.0f;
    float orbitR = 6.0f, orbitA = 0.0f, orbitY = 0.0f, orbitSpeed = 0.1f;
};

struct Engine {
    int width = 1, height = 1;
    float aspect = 1.0f;
    Vec3 bound{10.0f, 11.0f, 11.0f};

    GLuint progParticle = 0, progCube = 0, progLine = 0;
    GLuint vaoParticle = 0, vboParticle = 0;
    GLuint vaoCube = 0, vboCube = 0, vboInstance = 0;
    GLuint vaoLine = 0, vboLine = 0;
    int lineCount = 0;

    struct { GLint viewProj, pointScale, time, cold, hot; } pu{};
    struct { GLint viewProj, camPos, lightDir, touch, touchActive; } cu{};
    struct { GLint viewProj, color; } lu{};

    std::vector<float> px, py, pz, vx, vy, vz, gpu;
    int active = kMaxParticles;

    Cube cubes[kCubeCount];
    std::vector<float> inst;

    int gx = 1, gy = 1, gz = 1;
    std::vector<int> head;
    int entryCube[kMaxEntries]{};
    int entryNext[kMaxEntries]{};
    int entryCount = 0;

    TouchPoint touch[kMaxTouch];
    bool anyTouch = false;
    Vec3 primaryTouch{0, 0, 0};

    Mat4 viewProj{};
    Vec3 eye{0, 0, 32}, fwd{0, 0, -1}, right{1, 0, 0}, up{0, 1, 0};
    float time = 0.0f;

    std::chrono::steady_clock::time_point last{};
    bool haveLast = false;
    float emaFrame = 16.7f, emaCpu = 3.0f;
    long frames = 0;

    std::atomic<bool> paused{false};
    std::atomic<bool> gravity{false};
    std::atomic<bool> showCubes{true};
    std::atomic<bool> collision{true};
    std::atomic<bool> adaptive{true};
    std::atomic<int> target{kMaxParticles};
    std::atomic<float> force{1.0f};

    std::atomic<float> fps{0.0f};
    std::atomic<float> frameMs{0.0f};
    std::atomic<float> cpuMs{0.0f};
    std::atomic<float> activeOut{0.0f};

    bool ok = false;
};

Engine* gEngine = nullptr;
std::mutex gInfoMutex;
std::string gInfo = "GPU: kutilmoqda...";

// ---------------- GL yordamchilari ----------------
GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLsizei n = 0;
        glGetShaderInfoLog(s, sizeof(log), &n, log);
        LOGE("Shader xato: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint linkProgram(const char* vsSrc, const char* fsSrc) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLsizei n = 0;
        glGetProgramInfoLog(p, sizeof(log), &n, log);
        LOGE("Link xato: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

void pushVert(std::vector<float>& v, const Vec3& p) {
    v.push_back(p.x);
    v.push_back(p.y);
    v.push_back(p.z);
}

void pushFace(std::vector<float>& v, const Vec3& n,
              const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
    const Vec3 pts[6] = {a, b, c, a, c, d};
    for (const Vec3& p : pts) {
        pushVert(v, p);
        pushVert(v, n);
    }
}

std::vector<float> cubeMesh() {
    std::vector<float> v;
    v.reserve(36 * 6);
    const float s = 1.0f;
    pushFace(v, {0, 0, 1}, {-s, -s, s}, {s, -s, s}, {s, s, s}, {-s, s, s});
    pushFace(v, {0, 0, -1}, {s, -s, -s}, {-s, -s, -s}, {-s, s, -s}, {s, s, -s});
    pushFace(v, {1, 0, 0}, {s, -s, s}, {s, -s, -s}, {s, s, -s}, {s, s, s});
    pushFace(v, {-1, 0, 0}, {-s, -s, -s}, {-s, -s, s}, {-s, s, s}, {-s, s, -s});
    pushFace(v, {0, 1, 0}, {-s, s, s}, {s, s, s}, {s, s, -s}, {-s, s, -s});
    pushFace(v, {0, -1, 0}, {-s, -s, -s}, {s, -s, -s}, {s, -s, s}, {-s, -s, s});
    return v;
}

void buildLines(Engine& e) {
    std::vector<float> v;
    const float X = e.bound.x, Y = e.bound.y, Z = e.bound.z;
    const Vec3 c[8] = {
        {-X, -Y, -Z}, {X, -Y, -Z}, {X, -Y, Z}, {-X, -Y, Z},
        {-X, Y, -Z}, {X, Y, -Z}, {X, Y, Z}, {-X, Y, Z}
    };
    const int idx[24] = {0, 1, 1, 2, 2, 3, 3, 0, 4, 5, 5, 6, 6, 7, 7, 4, 0, 4, 1, 5, 2, 6, 3, 7};
    for (int i : idx) pushVert(v, c[i]);
    for (float x = -X; x <= X + 0.001f; x += 2.0f) {
        pushVert(v, Vec3{x, -Y, -Z});
        pushVert(v, Vec3{x, -Y, Z});
    }
    for (float z = -Z; z <= Z + 0.001f; z += 2.0f) {
        pushVert(v, Vec3{-X, -Y, z});
        pushVert(v, Vec3{X, -Y, z});
    }
    e.lineCount = static_cast<int>(v.size() / 3);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboLine);
    glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(float), v.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void destroyGL(Engine& e) {
    if (e.vboParticle) glDeleteBuffers(1, &e.vboParticle);
    if (e.vboCube) glDeleteBuffers(1, &e.vboCube);
    if (e.vboInstance) glDeleteBuffers(1, &e.vboInstance);
    if (e.vboLine) glDeleteBuffers(1, &e.vboLine);
    if (e.vaoParticle) glDeleteVertexArrays(1, &e.vaoParticle);
    if (e.vaoCube) glDeleteVertexArrays(1, &e.vaoCube);
    if (e.vaoLine) glDeleteVertexArrays(1, &e.vaoLine);
    if (e.progParticle) glDeleteProgram(e.progParticle);
    if (e.progCube) glDeleteProgram(e.progCube);
    if (e.progLine) glDeleteProgram(e.progLine);
    e.vboParticle = e.vboCube = e.vboInstance = e.vboLine = 0;
    e.vaoParticle = e.vaoCube = e.vaoLine = 0;
    e.progParticle = e.progCube = e.progLine = 0;
}

bool createGL(Engine& e) {
    e.progParticle = linkProgram(kParticleVS, kParticleFS);
    e.progCube = linkProgram(kCubeVS, kCubeFS);
    e.progLine = linkProgram(kLineVS, kLineFS);
    if (!e.progParticle || !e.progCube || !e.progLine) return false;

    e.pu.viewProj = glGetUniformLocation(e.progParticle, "uViewProj");
    e.pu.pointScale = glGetUniformLocation(e.progParticle, "uPointScale");
    e.pu.time = glGetUniformLocation(e.progParticle, "uTime");
    e.pu.cold = glGetUniformLocation(e.progParticle, "uCold");
    e.pu.hot = glGetUniformLocation(e.progParticle, "uHot");

    e.cu.viewProj = glGetUniformLocation(e.progCube, "uViewProj");
    e.cu.camPos = glGetUniformLocation(e.progCube, "uCamPos");
    e.cu.lightDir = glGetUniformLocation(e.progCube, "uLightDir");
    e.cu.touch = glGetUniformLocation(e.progCube, "uTouch");
    e.cu.touchActive = glGetUniformLocation(e.progCube, "uTouchActive");

    e.lu.viewProj = glGetUniformLocation(e.progLine, "uViewProj");
    e.lu.color = glGetUniformLocation(e.progLine, "uColor");

    // Zarrachalar: vec3 pos + float speed (stride 16 bayt)
    glGenVertexArrays(1, &e.vaoParticle);
    glGenBuffers(1, &e.vboParticle);
    glBindVertexArray(e.vaoParticle);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboParticle);
    glBufferData(GL_ARRAY_BUFFER, static_cast<size_t>(kMaxParticles) * 4 * sizeof(float),
                 nullptr, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 4 * sizeof(float), static_cast<void*>(nullptr));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glBindVertexArray(0);

    // Kublar: mesh + instance atributlari
    std::vector<float> mesh = cubeMesh();
    glGenVertexArrays(1, &e.vaoCube);
    glGenBuffers(1, &e.vboCube);
    glGenBuffers(1, &e.vboInstance);
    glBindVertexArray(e.vaoCube);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboCube);
    glBufferData(GL_ARRAY_BUFFER, mesh.size() * sizeof(float), mesh.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), static_cast<void*>(nullptr));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glBindBuffer(GL_ARRAY_BUFFER, e.vboInstance);
    glBufferData(GL_ARRAY_BUFFER, static_cast<size_t>(kCubeCount) * 12 * sizeof(float),
                 nullptr, GL_DYNAMIC_DRAW);
    for (int loc = 2; loc <= 4; ++loc) {
        glEnableVertexAttribArray(loc);
        glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, 12 * sizeof(float),
                              reinterpret_cast<void*>((loc - 2) * 4 * sizeof(float)));
        glVertexAttribDivisor(loc, 1);
    }
    glBindVertexArray(0);

    // To'r chiziqlari
    glGenVertexArrays(1, &e.vaoLine);
    glGenBuffers(1, &e.vboLine);
    glBindVertexArray(e.vaoLine);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboLine);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), static_cast<void*>(nullptr));
    glBindVertexArray(0);
    buildLines(e);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

// ---------------- Boshlang'ich holat ----------------
void seedParticles(Engine& e) {
    std::mt19937 rng(12345u);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    for (int i = 0; i < kMaxParticles; ++i) {
        float a = u(rng) * 3.14159265f;
        float rr = std::sqrt(std::fabs(u(rng)));
        float x = std::cos(a) * rr * e.bound.x * 0.95f;
        float y = u(rng) * e.bound.y * 0.9f;
        float z = std::sin(a) * rr * e.bound.z * 0.95f;
        e.px[i] = x; e.py[i] = y; e.pz[i] = z;
        e.vx[i] = u(rng) * 2.0f;
        e.vy[i] = u(rng) * 2.0f;
        e.vz[i] = u(rng) * 2.0f;
        int o = i * 4;
        e.gpu[o] = x; e.gpu[o + 1] = y; e.gpu[o + 2] = z; e.gpu[o + 3] = 0.0f;
    }
}

void seedCubes(Engine& e) {
    std::mt19937 rng(777u);
    std::uniform_real_distribution<float> u(0.0f, 1.0f);
    const float pal[6][3] = {
        {0.25f, 0.85f, 1.00f}, {0.55f, 0.45f, 1.00f}, {1.00f, 0.35f, 0.65f},
        {0.35f, 1.00f, 0.75f}, {1.00f, 0.75f, 0.30f}, {0.40f, 0.60f, 1.00f}
    };
    for (int i = 0; i < kCubeCount; ++i) {
        Cube& c = e.cubes[i];
        c.scale = 0.55f + u(rng) * 0.85f;
        c.orbitR = 4.5f + static_cast<float>(i % 4) * 2.6f;
        c.orbitA = static_cast<float>(i) / kCubeCount * 6.2831853f;
        c.orbitY = -6.0f + static_cast<float>(i % 5) * 3.0f;
        c.orbitSpeed = 0.10f + 0.05f * static_cast<float>(i % 3);
        c.pos = Vec3{std::cos(c.orbitA) * c.orbitR, c.orbitY, std::sin(c.orbitA) * c.orbitR};
        c.home = c.pos;
        c.vel = Vec3{0, 0, 0};
        c.spin0 = Vec3{(u(rng) - 0.5f) * 2.0f, (u(rng) - 0.5f) * 2.0f, (u(rng) - 0.5f) * 2.0f};
        c.angVel = c.spin0;
        c.rot = qaxis(Vec3{u(rng) - 0.5f, u(rng) - 0.5f, u(rng) - 0.5f}, u(rng) * 6.28f);
        c.r = pal[i % 6][0];
        c.g = pal[i % 6][1];
        c.b = pal[i % 6][2];
        float rad = c.scale * 1.732f + 0.30f;
        c.boundR2 = rad * rad;
    }
}

void rebuildGrid(Engine& e) {
    e.gx = std::max(1, static_cast<int>(std::ceil(2.0f * e.bound.x / kCell)));
    e.gy = std::max(1, static_cast<int>(std::ceil(2.0f * e.bound.y / kCell)));
    e.gz = std::max(1, static_cast<int>(std::ceil(2.0f * e.bound.z / kCell)));
    e.head.assign(static_cast<size_t>(e.gx) * e.gy * e.gz, -1);
}

inline int cellOf(const Engine& e, float x, float y, float z) {
    int ix = clampi(static_cast<int>((x + e.bound.x) / kCell), 0, e.gx - 1);
    int iy = clampi(static_cast<int>((y + e.bound.y) / kCell), 0, e.gy - 1);
    int iz = clampi(static_cast<int>((z + e.bound.z) / kCell), 0, e.gz - 1);
    return ix + e.gx * (iy + e.gy * iz);
}

void fillGrid(Engine& e) {
    std::fill(e.head.begin(), e.head.end(), -1);
    e.entryCount = 0;
    for (int i = 0; i < kCubeCount; ++i) {
        const Cube& c = e.cubes[i];
        float rad = c.scale * 1.732f + 0.2f;
        int x0 = clampi(static_cast<int>((c.pos.x - rad + e.bound.x) / kCell), 0, e.gx - 1);
        int x1 = clampi(static_cast<int>((c.pos.x + rad + e.bound.x) / kCell), 0, e.gx - 1);
        int y0 = clampi(static_cast<int>((c.pos.y - rad + e.bound.y) / kCell), 0, e.gy - 1);
        int y1 = clampi(static_cast<int>((c.pos.y + rad + e.bound.y) / kCell), 0, e.gy - 1);
        int z0 = clampi(static_cast<int>((c.pos.z - rad + e.bound.z) / kCell), 0, e.gz - 1);
        int z1 = clampi(static_cast<int>((c.pos.z + rad + e.bound.z) / kCell), 0, e.gz - 1);
        for (int iz = z0; iz <= z1; ++iz) {
            for (int iy = y0; iy <= y1; ++iy) {
                for (int ix = x0; ix <= x1; ++ix) {
                    if (e.entryCount >= kMaxEntries) return;
                    int cell = ix + e.gx * (iy + e.gy * iz);
                    int slot = e.entryCount++;
                    e.entryCube[slot] = i;
                    e.entryNext[slot] = e.head[cell];
                    e.head[cell] = slot;
                }
            }
        }
    }
}

// ---------------- Kamera va ekran -> dunyo ----------------
void updateCamera(Engine& e) {
    float a = e.time * 0.09f;
    float dist = 30.0f + 4.0f * fsin(e.time * 0.05f);
    e.eye = Vec3{std::cos(a) * dist, 5.0f + 3.5f * fsin(e.time * 0.07f), std::sin(a) * dist};
    const Vec3 target{0, 0, 0};
    Mat4 view = lookAt(e.eye, target, Vec3{0, 1, 0});
    Mat4 proj = perspective(kFov, e.aspect, 0.5f, 220.0f);
    e.viewProj = mat4mul(proj, view);
    e.fwd = normalize(target - e.eye);
    e.right = normalize(cross(e.fwd, Vec3{0, 1, 0}));
    e.up = cross(e.right, e.fwd);
}

Vec3 screenToWorld(const Engine& e, float sx, float sy) {
    float ndcX = (2.0f * sx / static_cast<float>(e.width)) - 1.0f;
    float ndcY = 1.0f - (2.0f * sy / static_cast<float>(e.height));
    float tanH = std::tan(kFov * 0.5f);
    Vec3 dir = normalize(e.right * (ndcX * tanH * e.aspect) + e.up * (ndcY * tanH) + e.fwd);
    float t = 30.0f;
    if (std::fabs(dir.z) > 1e-3f) {
        float tt = -e.eye.z / dir.z;
        if (tt > 2.0f && tt < 160.0f) t = tt;
    }
    Vec3 p = e.eye + dir * t;
    p.x = clampf(p.x, -e.bound.x, e.bound.x);
    p.y = clampf(p.y, -e.bound.y, e.bound.y);
    p.z = clampf(p.z, -e.bound.z, e.bound.z);
    return p;
}

// ---------------- Fizika ----------------
void simulate(Engine& e, float dt) {
    const float t = e.time;
    const float force = e.force.load();
    const bool grav = e.gravity.load();
    const bool cubes = e.showCubes.load();
    const bool collide = e.collision.load() && cubes;

    // 1) Kublar: spring + barmoq kuchi + o'zaro itarilish + aylanish
    for (int i = 0; i < kCubeCount; ++i) {
        Cube& c = e.cubes[i];
        float ang = c.orbitA + t * c.orbitSpeed;
        c.home = Vec3{std::cos(ang) * c.orbitR,
                      c.orbitY + 1.6f * fsin(t * 0.5f + static_cast<float>(i)),
                      std::sin(ang) * c.orbitR};
        Vec3 f = (c.home - c.pos) * 4.0f - c.vel * 2.2f;

        for (int k = 0; k < kMaxTouch; ++k) {
            if (!e.touch[k].active) continue;
            Vec3 d = c.pos - e.touch[k].world;
            float d2 = dot(d, d) + 3.0f;
            float sgn = e.touch[k].sign;
            f += normalize(d) * (260.0f * force * sgn / d2);
            c.angVel += cross(d, Vec3{0, 1, 0}) * (1.2f * force * sgn / d2);
        }
        for (int j = 0; j < kCubeCount; ++j) {
            if (j == i) continue;
            Vec3 d = c.pos - e.cubes[j].pos;
            float d2 = dot(d, d);
            float minD = (c.scale + e.cubes[j].scale) * 1.9f;
            if (d2 < minD * minD && d2 > 1e-4f) {
                f += normalize(d) * ((minD - std::sqrt(d2)) * 18.0f);
            }
        }

        c.vel += f * dt;
        float sp = length(c.vel);
        if (sp > 30.0f) c.vel = c.vel * (30.0f / sp);
        c.pos += c.vel * dt;

        if (c.pos.x < -e.bound.x) { c.pos.x = -e.bound.x; c.vel.x = std::fabs(c.vel.x) * 0.5f; }
        if (c.pos.x > e.bound.x) { c.pos.x = e.bound.x; c.vel.x = -std::fabs(c.vel.x) * 0.5f; }
        if (c.pos.y < -e.bound.y) { c.pos.y = -e.bound.y; c.vel.y = std::fabs(c.vel.y) * 0.5f; }
        if (c.pos.y > e.bound.y) { c.pos.y = e.bound.y; c.vel.y = -std::fabs(c.vel.y) * 0.5f; }
        if (c.pos.z < -e.bound.z) { c.pos.z = -e.bound.z; c.vel.z = std::fabs(c.vel.z) * 0.5f; }
        if (c.pos.z > e.bound.z) { c.pos.z = e.bound.z; c.vel.z = -std::fabs(c.vel.z) * 0.5f; }

        c.angVel += (c.spin0 - c.angVel) * (0.6f * dt);
        float aw = length(c.angVel);
        if (aw > 6.0f) c.angVel = c.angVel * (6.0f / aw);
        c.rot = qintegrate(c.rot, c.angVel, dt);
        c.pulse = 0.4f + 0.6f * std::fabs(fsin(t * 1.3f + static_cast<float>(i)));
    }

    if (collide) fillGrid(e);

    // 2) Faol barmoqlarni yig'ish
    Vec3 tp[kMaxTouch];
    float ts[kMaxTouch];
    int tn = 0;
    for (int k = 0; k < kMaxTouch; ++k) {
        if (!e.touch[k].active) continue;
        tp[tn] = e.touch[k].world;
        ts[tn] = e.touch[k].sign * force;
        ++tn;
    }

    // 3) Zarrachalar (SoA, issiq tsikl)
    const float bx = e.bound.x, by = e.bound.y, bz = e.bound.z;
    const float damp = std::max(0.0f, 1.0f - 0.9f * dt);
    const float flow = 3.2f;
    const float maxSp2 = kMaxSpeed * kMaxSpeed;
    float* gpu = e.gpu.data();

    for (int i = 0; i < e.active; ++i) {
        float x = e.px[i], y = e.py[i], z = e.pz[i];
        float ux = e.vx[i], uy = e.vy[i], uz = e.vz[i];

        // Oqim maydoni + markazga yumshoq tortish
        float ax = fsin(y * 0.33f + t * 0.70f) * flow - x * 0.25f;
        float ay = fsin(z * 0.29f - t * 0.55f) * flow - y * 0.25f;
        float az = fsin(x * 0.31f + t * 0.62f) * flow - z * 0.25f;
        if (grav) ay -= 12.0f;

        // Barmoq: tortish/itarish + girdob
        for (int k = 0; k < tn; ++k) {
            float dx = tp[k].x - x, dy = tp[k].y - y, dz = tp[k].z - z;
            float d2 = dx * dx + dy * dy + dz * dz + 2.5f;
            float inv = 1.0f / std::sqrt(d2);
            float fm = 420.0f * ts[k] / d2;
            ax += dx * inv * fm;
            ay += dy * inv * fm;
            az += dz * inv * fm;
            float sw = 150.0f * ts[k] / d2;
            ax += dz * inv * sw;
            az -= dx * inv * sw;
        }

        ux = (ux + ax * dt) * damp;
        uy = (uy + ay * dt) * damp;
        uz = (uz + az * dt) * damp;

        float sp2 = ux * ux + uy * uy + uz * uz;
        if (sp2 > maxSp2) {
            float s = kMaxSpeed / std::sqrt(sp2);
            ux *= s; uy *= s; uz *= s;
        }

        x += ux * dt;
        y += uy * dt;
        z += uz * dt;

        // Kub bilan haqiqiy OBB to'qnashuv (grid orqali nomzodlar)
        if (collide) {
            int cell = cellOf(e, x, y, z);
            for (int s = e.head[cell]; s != -1; s = e.entryNext[s]) {
                const Cube& c = e.cubes[e.entryCube[s]];
                float dx = x - c.pos.x, dy = y - c.pos.y, dz = z - c.pos.z;
                if (dx * dx + dy * dy + dz * dz > c.boundR2) continue;

                Quat inv = qconj(c.rot);
                Vec3 lp = qrot(inv, Vec3{dx, dy, dz});
                float hs = c.scale;
                float ex = hs - std::fabs(lp.x);
                float ey = hs - std::fabs(lp.y);
                float ez = hs - std::fabs(lp.z);
                if (ex <= 0.0f || ey <= 0.0f || ez <= 0.0f) continue;

                Vec3 n{0, 0, 0};
                if (ex <= ey && ex <= ez) {
                    float sg = lp.x < 0.0f ? -1.0f : 1.0f;
                    lp.x = sg * hs * 1.02f;
                    n.x = sg;
                } else if (ey <= ez) {
                    float sg = lp.y < 0.0f ? -1.0f : 1.0f;
                    lp.y = sg * hs * 1.02f;
                    n.y = sg;
                } else {
                    float sg = lp.z < 0.0f ? -1.0f : 1.0f;
                    lp.z = sg * hs * 1.02f;
                    n.z = sg;
                }

                Vec3 wp = c.pos + qrot(c.rot, lp);
                x = wp.x; y = wp.y; z = wp.z;

                Vec3 cvLocal = qrot(inv, c.vel);
                Vec3 lv = qrot(inv, Vec3{ux, uy, uz}) - cvLocal;
                float vn = dot(lv, n);
                if (vn < 0.0f) lv = lv - n * (vn * 1.6f);  // restitutsiya 0.6
                lv = lv + cvLocal;
                Vec3 wv = qrot(c.rot, lv);
                ux = wv.x; uy = wv.y; uz = wv.z;
            }
        }

        // Chegara bilan to'qnashuv
        if (x < -bx) { x = -bx; ux = -ux * 0.55f; } else if (x > bx) { x = bx; ux = -ux * 0.55f; }
        if (y < -by) { y = -by; uy = -uy * 0.55f; } else if (y > by) { y = by; uy = -uy * 0.55f; }
        if (z < -bz) { z = -bz; uz = -uz * 0.55f; } else if (z > bz) { z = bz; uz = -uz * 0.55f; }

        e.px[i] = x; e.py[i] = y; e.pz[i] = z;
        e.vx[i] = ux; e.vy[i] = uy; e.vz[i] = uz;

        int o = i * 4;
        gpu[o] = x;
        gpu[o + 1] = y;
        gpu[o + 2] = z;
        gpu[o + 3] = std::sqrt(ux * ux + uy * uy + uz * uz);
    }
}

// ---------------- Render ----------------
void render(Engine& e) {
    glViewport(0, 0, e.width, e.height);
    glClearColor(0.015f, 0.020f, 0.035f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);

    if (e.showCubes.load()) {
        for (int i = 0; i < kCubeCount; ++i) {
            const Cube& c = e.cubes[i];
            float* d = e.inst.data() + i * 12;
            d[0] = c.pos.x; d[1] = c.pos.y; d[2] = c.pos.z; d[3] = c.scale;
            d[4] = c.rot.x; d[5] = c.rot.y; d[6] = c.rot.z; d[7] = c.rot.w;
            d[8] = c.r; d[9] = c.g; d[10] = c.b; d[11] = c.pulse;
        }
        glUseProgram(e.progCube);
        glUniformMatrix4fv(e.cu.viewProj, 1, GL_FALSE, e.viewProj.m);
        glUniform3f(e.cu.camPos, e.eye.x, e.eye.y, e.eye.z);
        glUniform3f(e.cu.lightDir, 0.45f, 0.85f, 0.35f);
        glUniform3f(e.cu.touch, e.primaryTouch.x, e.primaryTouch.y, e.primaryTouch.z);
        glUniform1f(e.cu.touchActive, e.anyTouch ? 1.0f : 0.0f);
        glBindVertexArray(e.vaoCube);
        glBindBuffer(GL_ARRAY_BUFFER, e.vboInstance);
        glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<size_t>(kCubeCount) * 12 * sizeof(float),
                        e.inst.data());
        glDrawArraysInstanced(GL_TRIANGLES, 0, 36, kCubeCount);
    }

    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);

    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glUseProgram(e.progLine);
    glUniformMatrix4fv(e.lu.viewProj, 1, GL_FALSE, e.viewProj.m);
    glUniform4f(e.lu.color, 0.18f, 0.45f, 0.70f, 0.30f);
    glBindVertexArray(e.vaoLine);
    glDrawArrays(GL_LINES, 0, e.lineCount);

    glBlendFunc(GL_ONE, GL_ONE);
    glUseProgram(e.progParticle);
    glUniformMatrix4fv(e.pu.viewProj, 1, GL_FALSE, e.viewProj.m);
    float pscale = static_cast<float>(e.height) * 0.030f *
                   std::sqrt(static_cast<float>(kMaxParticles) / std::max(1, e.active));
    glUniform1f(e.pu.pointScale, pscale);
    glUniform1f(e.pu.time, e.time);
    glUniform3f(e.pu.cold, 0.20f, 0.55f, 1.00f);
    glUniform3f(e.pu.hot, 1.00f, 0.45f, 0.75f);
    glBindVertexArray(e.vaoParticle);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboParticle);
    glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<size_t>(e.active) * 4 * sizeof(float),
                    e.gpu.data());
    glDrawArrays(GL_POINTS, 0, e.active);

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void frame(Engine& e) {
    if (!e.ok) {
        glClearColor(0.02f, 0.02f, 0.04f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    auto now = std::chrono::steady_clock::now();
    float raw = e.haveLast ? std::chrono::duration<float>(now - e.last).count() : (1.0f / 60.0f);
    e.last = now;
    e.haveLast = true;
    raw = clampf(raw, 0.0005f, 0.1f);
    e.emaFrame += (raw * 1000.0f - e.emaFrame) * 0.08f;

    float dt = clampf(raw, 0.0008f, 0.0333f);
    if (!e.paused.load()) {
        e.time += dt;
        updateCamera(e);
        simulate(e, dt);
    }

    render(e);

    auto end = std::chrono::steady_clock::now();
    float cpu = std::chrono::duration<float, std::milli>(end - now).count();
    e.emaCpu += (cpu - e.emaCpu) * 0.1f;

    e.fps.store(1000.0f / std::max(0.5f, e.emaFrame));
    e.frameMs.store(e.emaFrame);
    e.cpuMs.store(e.emaCpu);
    e.activeOut.store(static_cast<float>(e.active));

    ++e.frames;
    int tgt = clampi(e.target.load(), 1000, kMaxParticles);
    if (e.adaptive.load()) {
        if (e.frames % 20 == 0) {
            if (e.emaFrame > 21.0f) {
                e.active = std::max(6000, e.active - 3000);
            } else if (e.emaFrame < 17.5f) {
                e.active = std::min(tgt, e.active + 2000);
            }
        }
        if (e.active > tgt) e.active = tgt;
    } else {
        e.active = tgt;
    }
}

void applySize(Engine& e, int w, int h) {
    e.width = std::max(1, w);
    e.height = std::max(1, h);
    e.aspect = static_cast<float>(e.width) / static_cast<float>(e.height);
    e.bound = Vec3{clampf(11.0f * e.aspect, 5.0f, 24.0f), 11.0f, 11.0f};
    rebuildGrid(e);
    updateCamera(e);
}

}  // namespace

// ==================== JNI ====================
extern "C" {

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeInit(JNIEnv* env, jobject, jint w, jint h) {
    initLut();
    if (!gEngine) {
        gEngine = new Engine();
        Engine& e = *gEngine;
        e.px.resize(kMaxParticles);
        e.py.resize(kMaxParticles);
        e.pz.resize(kMaxParticles);
        e.vx.resize(kMaxParticles);
        e.vy.resize(kMaxParticles);
        e.vz.resize(kMaxParticles);
        e.gpu.resize(static_cast<size_t>(kMaxParticles) * 4);
        e.inst.resize(static_cast<size_t>(kCubeCount) * 12);
        seedCubes(e);
    }
    Engine& e = *gEngine;
    destroyGL(e);
    applySize(e, static_cast<int>(w), static_cast<int>(h));
    seedParticles(e);
    e.active = clampi(e.target.load(), 1000, kMaxParticles);
    e.time = 0.0f;
    e.haveLast = false;
    e.ok = createGL(e);
    updateCamera(e);

    const char* vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
    const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    std::string info = std::string("GPU: ") + (renderer ? renderer : "?") + " | " +
                       (vendor ? vendor : "?") + " | " + (version ? version : "?");
    if (!e.ok) info = "XATO: ES 3.0 resurslari yaratilmadi. " + info;
    {
        std::lock_guard<std::mutex> lock(gInfoMutex);
        gInfo = info;
    }
    LOGI("%s", info.c_str());
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeResize(JNIEnv*, jobject, jint w, jint h) {
    if (!gEngine) return;
    Engine& e = *gEngine;
    applySize(e, static_cast<int>(w), static_cast<int>(h));
    if (e.ok) buildLines(e);
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeDrawFrame(JNIEnv*, jobject) {
    if (gEngine) frame(*gEngine);
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeTouch(JNIEnv*, jobject, jint action, jint id,
                                                  jfloat x, jfloat y) {
    if (!gEngine) return;
    Engine& e = *gEngine;

    if (action == 3) {
        for (auto& t : e.touch) { t.active = false; t.id = -1; }
        e.anyTouch = false;
        return;
    }

    int slot = -1;
    for (int i = 0; i < kMaxTouch; ++i) {
        if (e.touch[i].active && e.touch[i].id == id) { slot = i; break; }
    }

    if (action == 2) {
        if (slot >= 0) { e.touch[slot].active = false; e.touch[slot].id = -1; }
    } else {
        if (slot < 0) {
            for (int i = 0; i < kMaxTouch; ++i) {
                if (!e.touch[i].active) { slot = i; break; }
            }
        }
        if (slot < 0) slot = 0;
        e.touch[slot].active = true;
        e.touch[slot].id = id;
        e.touch[slot].world = screenToWorld(e, static_cast<float>(x), static_cast<float>(y));
    }

    int first = -1;
    for (int i = 0; i < kMaxTouch; ++i) {
        if (e.touch[i].active) { first = i; break; }
    }
    for (int i = 0; i < kMaxTouch; ++i) {
        if (e.touch[i].active) e.touch[i].sign = (i == first) ? 1.0f : -1.0f;
    }
    e.anyTouch = first >= 0;
    if (e.anyTouch) e.primaryTouch = e.touch[first].world;
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeSetPaused(JNIEnv*, jobject, jboolean v) {
    if (gEngine) gEngine->paused.store(v == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeSetGravity(JNIEnv*, jobject, jboolean v) {
    if (gEngine) gEngine->gravity.store(v == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeSetCubes(JNIEnv*, jobject, jboolean v) {
    if (gEngine) gEngine->showCubes.store(v == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeSetCollision(JNIEnv*, jobject, jboolean v) {
    if (gEngine) gEngine->collision.store(v == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeSetAdaptive(JNIEnv*, jobject, jboolean v) {
    if (gEngine) gEngine->adaptive.store(v == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeSetTargetParticles(JNIEnv*, jobject, jint count) {
    if (gEngine) gEngine->target.store(clampi(static_cast<int>(count), 1000, kMaxParticles));
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeSetForce(JNIEnv*, jobject, jfloat force) {
    if (gEngine) gEngine->force.store(clampf(static_cast<float>(force), 0.05f, 5.0f));
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeReset(JNIEnv*, jobject) {
    if (!gEngine) return;
    Engine& e = *gEngine;
    seedParticles(e);
    seedCubes(e);
    e.time = 0.0f;
    e.haveLast = false;
    for (auto& t : e.touch) { t.active = false; t.id = -1; }
    e.anyTouch = false;
    updateCamera(e);
}

JNIEXPORT jfloatArray JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeStats(JNIEnv* env, jobject) {
    float values[5] = {0.0f, 0.0f, 0.0f, 0.0f, static_cast<float>(kCubeCount)};
    if (gEngine) {
        values[0] = gEngine->fps.load();
        values[1] = gEngine->frameMs.load();
        values[2] = gEngine->cpuMs.load();
        values[3] = gEngine->activeOut.load();
    }
    jfloatArray arr = env->NewFloatArray(5);
    if (arr) env->SetFloatArrayRegion(arr, 0, 5, values);
    return arr;
}

JNIEXPORT jstring JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeGpuInfo(JNIEnv* env, jobject) {
    std::string copy;
    {
        std::lock_guard<std::mutex> lock(gInfoMutex);
        copy = gInfo;
    }
    return env->NewStringUTF(copy.c_str());
}

JNIEXPORT void JNICALL
Java_uz_dev_gpuparticles_NativeEngine_nativeDestroy(JNIEnv*, jobject) {
    if (!gEngine) return;
    destroyGL(*gEngine);
    delete gEngine;
    gEngine = nullptr;
}

}  // extern "C"
