#include <jni.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <cmath>
#include <vector>
#include "world_core.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "AnimeWorld", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "AnimeWorld", __VA_ARGS__)

struct Vec3 { float x, y, z; };
struct Mat4 { float m[16]; };

static Vec3 v3_sub(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
static Vec3 v3_cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
static Vec3 v3_norm(Vec3 a) {
    float l = sqrtf(a.x*a.x + a.y*a.y + a.z*a.z);
    return (l > 1e-5f) ? Vec3{a.x/l, a.y/l, a.z/l} : Vec3{0,1,0};
}

static Mat4 mat4_mul(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row)
            r.m[c*4+row] = a.m[row]*b.m[c*4] + a.m[4+row]*b.m[c*4+1] + a.m[8+row]*b.m[c*4+2] + a.m[12+row]*b.m[c*4+3];
    return r;
}

static Mat4 mat4_perspective(float fovy, float aspect, float zn, float zf) {
    Mat4 r{};
    float f = 1.0f / tanf(fovy * 0.5f);
    r.m[0] = f / aspect; r.m[5] = f;
    r.m[10] = (zf + zn) / (zn - zf); r.m[11] = -1.0f;
    r.m[14] = (2.0f * zf * zn) / (zn - zf);
    return r;
}

static Mat4 mat4_lookat(Vec3 eye, Vec3 ctr) {
    Vec3 f = v3_norm(v3_sub(ctr, eye));
    Vec3 s = v3_norm(v3_cross(f, {0,1,0}));
    Vec3 u = v3_cross(s, f);
    Mat4 r{};
    r.m[0]=s.x; r.m[4]=s.y; r.m[8]=s.z;
    r.m[1]=u.x; r.m[5]=u.y; r.m[9]=u.z;
    r.m[2]=-f.x; r.m[6]=-f.y; r.m[10]=-f.z;
    r.m[12]=-(s.x*eye.x+s.y*eye.y+s.z*eye.z);
    r.m[13]=-(u.x*eye.x+u.y*eye.y+u.z*eye.z);
    r.m[14]= (f.x*eye.x+f.y*eye.y+f.z*eye.z);
    r.m[15]=1.0f;
    return r;
}

static GLuint make_prog(const char* vs, const char* fs) {
    auto comp = [](GLenum t, const char* s) {
        GLuint id = glCreateShader(t);
        glShaderSource(id, 1, &s, nullptr);
        glCompileShader(id);
        GLint ok = 0; glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
        if (!ok) { char b[512]; glGetShaderInfoLog(id, 512, nullptr, b); LOGE("Shader: %s", b); }
        return id;
    };
    GLuint v = comp(GL_VERTEX_SHADER, vs), f = comp(GL_FRAGMENT_SHADER, fs);
    GLuint p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p);
    glDeleteShader(v); glDeleteShader(f);
    return p;
}

// === 1. MAKOTO SHINKAI / GHIBLI SUNLIT SKY ===
static const char* SKY_VS = R"(#version 300 es
out vec2 vUV;
void main() {
    vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    vUV = p * 0.5 + 0.5;
    gl_Position = vec4(p, 0.9999, 1.0);
})";

static const char* SKY_FS = R"(#version 300 es
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
in vec2 vUV;
uniform float uTime;
uniform float uAspect;
out vec4 FragColor;

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i+vec2(1,0)), f.x),
               mix(hash(i+vec2(0,1)), hash(i+vec2(1,1)), f.x), f.y);
}
float fbm(vec2 p) { return vnoise(p)*0.55 + vnoise(p*2.07)*0.30 + vnoise(p*4.13)*0.15; }

void main() {
    vec2 uv = vUV;
    float h = clamp(uv.y * 1.12, 0.0, 1.0);
    vec3 col = mix(vec3(0.98, 0.94, 0.84), vec3(0.42, 0.74, 0.96), smoothstep(0.0, 0.48, h));
    col = mix(col, vec3(0.14, 0.40, 0.82), smoothstep(0.36, 1.0, h));

    // Warm sun & soft Mie scatter behind tree canopy
    vec2 sunPos = vec2(0.70, 0.76);
    float sd = length((uv - sunPos) * vec2(uAspect, 1.0));
    col += vec3(1.0, 0.88, 0.62) * exp(-sd * 2.5) * 0.42;
    col += vec3(1.0, 0.97, 0.85) * exp(-sd * 9.0) * 0.55;
    col = mix(col, vec3(1.0, 0.99, 0.94), smoothstep(0.044, 0.028, sd));

    // Fluffy anime cumulus clouds
    if (uv.y > 0.22) {
        vec2 cuv = vec2((uv.x - 0.5) * uAspect / (uv.y + 0.14), 1.0 / (uv.y + 0.14));
        cuv = cuv * 0.68 + vec2(uTime * 0.010, 0.0);
        float c = fbm(cuv * 1.35);
        float cloud = smoothstep(0.49, 0.66, c) * smoothstep(0.22, 0.36, uv.y);
        float lit = smoothstep(0.44, 0.72, fbm(cuv * 1.35 + vec2(0.12, 0.08)));
        col = mix(col, mix(vec3(0.68, 0.79, 0.92), vec3(1.0, 0.985, 0.94), lit), cloud * 0.90);
    }
    FragColor = vec4(col, 1.0);
})";

// === 2. MEADOW GROUND WITH DAPPLED TREE SHADOW ===
static const char* GROUND_VS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
uniform mat4 uVP;
out vec3 vNormal;
out vec3 vWorldPos;
void main() {
    vNormal = aNormal;
    vWorldPos = aPos;
    gl_Position = uVP * vec4(aPos, 1.0);
})";

static const char* GROUND_FS = R"(#version 300 es
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
in vec3 vNormal;
in vec3 vWorldPos;
uniform vec3 uCamPos;
uniform float uTime;
uniform vec3 uTreePos;
out vec4 FragColor;

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i+vec2(1,0)), f.x),
               mix(hash(i+vec2(0,1)), hash(i+vec2(1,1)), f.x), f.y);
}

void main() {
    vec3 N = normalize(vNormal);
    vec3 L = normalize(vec3(0.62, 0.72, 0.30));
    float ndl = smoothstep(0.25, 0.75, dot(N, L) * 0.5 + 0.5);

    float macro = vnoise(vWorldPos.xz * 0.14);
    float micro = vnoise(vWorldPos.xz * 1.9);
    vec3 base = mix(vec3(0.16, 0.42, 0.21), vec3(0.46, 0.74, 0.26), macro);
    base *= (0.88 + 0.20 * micro);

    // Dappled sunlight shadow cast by the hero anime tree!
    vec2 shCenter = uTreePos.xz + vec2(-1.4, 0.65);
    vec2 rel = vWorldPos.xz - shCenter;
    float shDist = length(rel * vec2(0.85, 1.08));
    float dapple = vnoise(rel * 1.8 + vec2(uTime * 0.35, uTime * 0.22));
    float leafHole = smoothstep(0.38, 0.72, dapple);
    float treeShadow = (1.0 - smoothstep(2.6, 5.2, shDist)) * (0.45 + 0.55 * leafHole);
    float lit = mix(ndl, ndl * 0.38, treeShadow);

    // Warm sunlit grass & cool blue-teal anime shadow
    vec3 col = base * mix(vec3(0.24, 0.46, 0.58), vec3(1.08, 1.00, 0.84), lit);

    float fog = smoothstep(18.0, 56.0, length(vWorldPos - uCamPos));
    FragColor = vec4(mix(col, vec3(0.80, 0.89, 0.92), fog), 1.0);
})";

// === 3. REALISTIC ANIME TREE TRUNK, ROOTS & BRANCHES (Bark Grain + Moss!) ===
static const char* TRUNK_VS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in float aHeightFrac;
uniform mat4 uVP;
out vec3 vNormal;
out vec3 vWorldPos;
out float vH;
void main() {
    vNormal = aNormal;
    vWorldPos = aPos;
    vH = aHeightFrac;
    gl_Position = uVP * vec4(aPos, 1.0);
})";

static const char* TRUNK_FS = R"(#version 300 es
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
in vec3 vNormal;
in vec3 vWorldPos;
in float vH;
uniform vec3 uCamPos;
out vec4 FragColor;

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i+vec2(1,0)), f.x),
               mix(hash(i+vec2(0,1)), hash(i+vec2(1,1)), f.x), f.y);
}

void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 L = normalize(vec3(0.62, 0.72, 0.30));

    // Vertical anime bark ridges
    float ang = atan(vWorldPos.z, vWorldPos.x);
    float ridge = vnoise(vec2(ang * 9.0, vWorldPos.y * 2.4));
    float groove = smoothstep(0.28, 0.76, ridge);

    vec3 barkDark = vec3(0.20, 0.14, 0.11);
    vec3 barkLit  = vec3(0.44, 0.31, 0.22);
    vec3 bark = mix(barkDark, barkLit, groove);

    // Subtle green moss climbing the roots & base
    float mossNoise = vnoise(vec2(ang * 5.0 + vWorldPos.y * 2.0, vWorldPos.y * 3.0));
    float mossMask = (1.0 - smoothstep(0.0, 0.34, vH)) * smoothstep(0.32, 0.65, mossNoise);
    bark = mix(bark, vec3(0.24, 0.44, 0.22), mossMask * 0.72);

    // 2-band anime cel lighting + warm rim edge
    float ndl = dot(N, L) * 0.5 + 0.5;
    float toon = smoothstep(0.32, 0.56, ndl) * 0.65 + smoothstep(0.72, 0.88, ndl) * 0.35;
    float ao = 0.52 + 0.48 * smoothstep(0.0, 0.25, vH);
    vec3 col = bark * ao * mix(vec3(0.36, 0.40, 0.56), vec3(1.10, 0.99, 0.86), toon);

    float rim = smoothstep(0.55, 0.90, 1.0 - max(dot(N, V), 0.0)) * smoothstep(0.2, 0.8, ndl);
    col += vec3(0.95, 0.85, 0.60) * rim * 0.28;

    // Slight darkening directly underneath the dense canopy
    float underCrown = smoothstep(2.2, 4.0, vWorldPos.y);
    col *= mix(1.0, 0.72, underCrown * 0.55);

    FragColor = vec4(col, 1.0);
})";

// === 4. HERO ANIME CANOPY (Unified Spherical Normal + Leaf Cutout + Subsurface Glow!) ===
static const char* CANOPY_VS = R"(#version 300 es
layout(location=0) in vec3 aLocalPos;
layout(location=1) in vec3 aLocalNorm;
layout(location=2) in vec4 aPuffPosR;   // world x, y, z, radius
layout(location=3) in float aPhase;
uniform mat4 uVP;
uniform float uTime;
uniform vec3 uCrownCenter;
out vec3 vCrownNorm;
out vec3 vLocalNorm;
out vec3 vWorldPos;
out float vPhase;
void main() {
    float wind = sin(uTime * 1.45 + aPhase + aPuffPosR.x * 0.35) * 0.095;
    vec3 puffOffset = vec3(wind, sin(uTime * 1.1 + aPhase) * 0.035, wind * 0.5);
    vec3 wp = aLocalPos * aPuffPosR.w + aPuffPosR.xyz + puffOffset;
    // Key Ghibli Trick: smooth normal radiating from crown center!
    vCrownNorm = normalize(wp - uCrownCenter + aLocalNorm * 0.22);
    vLocalNorm = aLocalNorm;
    vWorldPos = wp;
    vPhase = aPhase;
    gl_Position = uVP * vec4(wp, 1.0);
})";

static const char* CANOPY_FS = R"(#version 300 es
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
in vec3 vCrownNorm;
in vec3 vLocalNorm;
in vec3 vWorldPos;
in float vPhase;
uniform vec3 uCamPos;
out vec4 FragColor;

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i+vec2(1,0)), f.x),
               mix(hash(i+vec2(0,1)), hash(i+vec2(1,1)), f.x), f.y);
}
float leafPattern(vec3 p) {
    float a = vnoise(p.xy * 4.4 + p.z * 2.1);
    float b = vnoise(p.yz * 7.8 - p.x * 3.2);
    return a * 0.62 + b * 0.38;
}

void main() {
    float lp = leafPattern(vWorldPos + vPhase);
    // Crisp leafy edge silhouette & tiny sunlit sky gaps inside the canopy!
    float edgeFade = abs(dot(normalize(vLocalNorm), normalize(uCamPos - vWorldPos)));
    if (lp < mix(0.46, 0.24, smoothstep(0.0, 0.65, edgeFade))) discard;

    vec3 N = normalize(vCrownNorm);
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 L = normalize(vec3(0.62, 0.72, 0.30));

    // 3-tier Ghibli cel shading across the entire unified tree crown
    float ndl = dot(N, L) * 0.5 + 0.5;
    ndl += (lp - 0.5) * 0.22; // leaf-level self-shadow breakup
    float band1 = smoothstep(0.32, 0.44, ndl);
    float band2 = smoothstep(0.66, 0.78, ndl);

    vec3 deepShadow = vec3(0.09, 0.28, 0.24); // rich cool emerald-teal
    vec3 midLeaf    = vec3(0.24, 0.58, 0.24); // lush sunlit green
    vec3 sunLeaf    = vec3(0.66, 0.86, 0.28); // golden-lime anime highlight

    vec3 col = mix(deepShadow, midLeaf, band1);
    col = mix(col, sunLeaf, band2);

    // Translucent golden subsurface backlight glow!
    float back = pow(clamp(dot(-V, L), 0.0, 1.0), 3.0);
    col += vec3(0.84, 0.94, 0.32) * back * smoothstep(0.25, 0.75, lp) * 0.42;

    // Soft bright sun-kissed rim
    float rim = smoothstep(0.50, 0.88, 1.0 - max(dot(N, V), 0.0));
    col += vec3(0.95, 0.98, 0.56) * rim * band1 * 0.22;

    float fog = smoothstep(22.0, 62.0, length(vWorldPos - uCamPos));
    FragColor = vec4(mix(col, vec3(0.80, 0.89, 0.92), fog), 1.0);
})";

// === 5. FALLING GOLDEN-GREEN ANIME LEAVES (1 draw call!) ===
static const char* LEAF_VS = R"(#version 300 es
layout(location=0) in vec4 aSeed; // x, y, z, phase
uniform mat4 uVP;
uniform float uTime;
uniform vec3 uTreePos;
out float vFade;
void main() {
    float t = mod(uTime * 0.26 + aSeed.w, 1.0);
    vec3 pos = uTreePos + vec3(
        aSeed.x + sin(uTime * 1.6 + aSeed.w * 12.0) * 1.15 - t * 2.2,
        6.2 - t * 6.0,
        aSeed.z + cos(uTime * 1.3 + aSeed.w * 9.0) * 0.85
    );
    gl_Position = uVP * vec4(pos, 1.0);
    gl_PointSize = 7.0 + 3.5 * sin(uTime * 3.0 + aSeed.w * 8.0);
    vFade = smoothstep(0.0, 0.12, t) * smoothstep(1.0, 0.82, t);
})";

static const char* LEAF_FS = R"(#version 300 es
precision mediump float;
in float vFade;
out vec4 FragColor;
void main() {
    vec2 p = (gl_PointCoord - 0.5) * vec2(1.0, 1.6);
    if (length(p) > 0.5) discard;
    FragColor = vec4(0.82, 0.92, 0.36, vFade * 0.92);
})";

static GLuint gSkyProg=0, gGroundProg=0, gTrunkProg=0, gCanopyProg=0, gLeafProg=0;
static GLuint gSkyVAO=0, gGroundVAO=0, gTrunkVAO=0, gCanopyVAO=0, gLeafVAO=0;
static GLsizei gGroundIdxCount=0, gTrunkIdxCount=0, gCanopyIdxCount=0;
static int gPuffCount=0, gLeafCount=48, gWidth=1, gHeight=1;
static PlayerState gPlayer;
static float gInputX=0, gInputZ=0, gTime=0;
static float gOrbitAngle=0.0f;
static const Vec3 TREE_POS = {0.0f, 0.0f, 0.0f};
static const Vec3 CROWN_CENTER = {0.0f, 4.9f, 0.0f};

static void append_tube(std::vector<float>& v, std::vector<unsigned int>& idx,
                        const std::vector<Vec3>& pts, const std::vector<float>& rads,
                        int seg, float h0, float h1) {
    unsigned int base = (unsigned int)(v.size() / 7);
    int rings = (int)pts.size();
    for (int i = 0; i < rings; ++i) {
        Vec3 tang = (i + 1 < rings) ? v3_norm(v3_sub(pts[i+1], pts[i])) : v3_norm(v3_sub(pts[i], pts[i-1]));
        Vec3 ref = (fabsf(tang.y) < 0.9f) ? Vec3{0,1,0} : Vec3{1,0,0};
        Vec3 right = v3_norm(v3_cross(tang, ref));
        Vec3 fwd = v3_cross(right, tang);
        float hf = h0 + (h1 - h0) * ((float)i / (float)(rings - 1));
        for (int s = 0; s <= seg; ++s) {
            float a = 6.2831853f * (float)s / (float)seg;
            float ca = cosf(a), sa = sinf(a);
            Vec3 n = {right.x*ca + fwd.x*sa, right.y*ca + fwd.y*sa, right.z*ca + fwd.z*sa};
            Vec3 p = {pts[i].x + n.x*rads[i], pts[i].y + n.y*rads[i], pts[i].z + n.z*rads[i]};
            v.insert(v.end(), {p.x, p.y, p.z, n.x, n.y, n.z, hf});
        }
    }
    for (int i = 0; i < rings - 1; ++i)
        for (int s = 0; s < seg; ++s) {
            unsigned int a = base + i*(seg+1) + s, b = a + seg + 1;
            idx.insert(idx.end(), {a, b, a+1, a+1, b, b+1});
        }
}

static void build_tree_trunk() {
    std::vector<float> v; std::vector<unsigned int> idx;

    // Curved organic main trunk (flares wide at base!)
    append_tube(v, idx,
        {{0.0f,-0.2f,0.0f}, {0.06f,0.7f,0.04f}, {0.14f,1.6f,-0.02f}, {0.08f,2.6f,-0.06f}, {-0.04f,3.6f,0.0f}, {0.02f,4.5f,0.06f}},
        {0.92f, 0.56f, 0.44f, 0.36f, 0.28f, 0.16f}, 12, 0.0f, 0.85f);

    // 5 gnarled buttress roots gripping the meadow
    for (int i = 0; i < 5; ++i) {
        float a = (float)i * 1.2566f + 0.3f;
        float ca = cosf(a), sa = sinf(a);
        append_tube(v, idx,
            {{ca*0.35f,0.95f,sa*0.35f}, {ca*0.72f,0.42f,sa*0.72f}, {ca*1.22f,0.08f,sa*1.22f}, {ca*1.65f,-0.12f,sa*1.65f}},
            {0.28f, 0.22f, 0.13f, 0.04f}, 7, 0.0f, 0.12f);
    }

    // 5 sweeping primary branches lifting into the crown
    const float bAng[5] = {0.2f, 1.45f, 2.75f, 4.05f, 5.25f};
    const float bStartY[5] = {2.7f, 2.95f, 2.8f, 3.1f, 3.25f};
    for (int i = 0; i < 5; ++i) {
        float ca = cosf(bAng[i]), sa = sinf(bAng[i]);
        append_tube(v, idx,
            {{0.04f, bStartY[i], 0.0f}, {ca*0.95f, bStartY[i]+0.75f, sa*0.95f}, {ca*1.95f, bStartY[i]+1.35f, sa*1.95f}, {ca*2.65f, bStartY[i]+1.72f, sa*2.65f}},
            {0.22f, 0.15f, 0.09f, 0.04f}, 7, 0.55f, 1.0f);
    }

    gTrunkIdxCount = (GLsizei)idx.size();
    GLuint vbo, ebo;
    glGenVertexArrays(1, &gTrunkVAO);
    glGenBuffers(1, &vbo); glGenBuffers(1, &ebo);
    glBindVertexArray(gTrunkVAO);
    glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, v.size()*sizeof(float), v.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo); glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size()*sizeof(unsigned int), idx.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 7*sizeof(float), (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 7*sizeof(float), (void*)(3*sizeof(float)));
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 7*sizeof(float), (void*)(6*sizeof(float)));
    glBindVertexArray(0);
}

static void build_tree_canopy() {
    // Low-poly smooth sphere for each leaf puff
    const int SEG = 12, RINGS = 8;
    std::vector<float> v; std::vector<unsigned int> idx;
    for (int r = 0; r <= RINGS; ++r) {
        float phi = 3.14159265f * (float)r / (float)RINGS;
        float sy = cosf(phi), sr = sinf(phi);
        for (int s = 0; s <= SEG; ++s) {
            float th = 6.2831853f * (float)s / (float)SEG;
            float sx = sr * cosf(th), sz = sr * sinf(th);
            v.insert(v.end(), {sx, sy * 0.82f, sz, sx, sy, sz});
        }
    }
    for (int r = 0; r < RINGS; ++r)
        for (int s = 0; s < SEG; ++s) {
            unsigned int a = r*(SEG+1)+s, b = a+SEG+1;
            idx.insert(idx.end(), {a, b, a+1, a+1, b, b+1});
        }
    gCanopyIdxCount = (GLsizei)idx.size();

    // 38 sculpted asymmetrical puffs forming a majestic Ghibli canopy!
    std::vector<float> posR;
    std::vector<float> phase;
    auto addPuff = [&](float x, float y, float z, float rad, float ph) {
        posR.insert(posR.end(), {x, y, z, rad});
        phase.push_back(ph);
    };

    // Core majestic dome
    addPuff( 0.0f, 5.45f, 0.0f, 1.95f, 0.2f);
    addPuff( 0.9f, 5.75f, 0.4f, 1.45f, 1.1f);
    addPuff(-0.8f, 5.65f,-0.5f, 1.50f, 2.3f);
    addPuff( 0.2f, 6.25f,-0.2f, 1.45f, 0.8f);
    addPuff(-0.6f, 6.05f, 0.6f, 1.25f, 1.7f);

    // Ring of sweeping branch crowns
    unsigned int seed = 771122u;
    auto rnd = [&]() { seed = seed*1664525u + 1013904223u; return (float)(seed & 0x00FFFFFFu)/(float)0x01000000u; };
    for (int i = 0; i < 16; ++i) {
        float a = (float)i * (6.2831853f / 16.0f) + (rnd() - 0.5f) * 0.25f;
        float dist = 1.95f + rnd() * 1.15f;
        float y = 4.15f + rnd() * 1.15f;
        addPuff(cosf(a)*dist, y, sinf(a)*dist, 1.05f + rnd() * 0.55f, rnd() * 6.28f);
    }
    // Upper sunlit silhouette tufts
    for (int i = 0; i < 12; ++i) {
        float a = (float)i * (6.2831853f / 12.0f) + rnd() * 0.4f;
        float dist = 1.10f + rnd() * 0.95f;
        float y = 5.35f + rnd() * 0.95f;
        addPuff(cosf(a)*dist, y, sinf(a)*dist, 0.85f + rnd() * 0.45f, rnd() * 6.28f);
    }
    // Low drooping edge clusters for realistic organic shape
    for (int i = 0; i < 5; ++i) {
        float a = (float)i * 1.2566f + 0.5f;
        addPuff(cosf(a)*2.85f, 3.85f + rnd()*0.3f, sinf(a)*2.85f, 0.92f, rnd()*6.28f);
    }
    gPuffCount = (int)phase.size();

    GLuint vbo, ebo, iv1, iv2;
    glGenVertexArrays(1, &gCanopyVAO);
    glGenBuffers(1, &vbo); glGenBuffers(1, &ebo); glGenBuffers(1, &iv1); glGenBuffers(1, &iv2);
    glBindVertexArray(gCanopyVAO);
    glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, v.size()*sizeof(float), v.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo); glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size()*sizeof(unsigned int), idx.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)(3*sizeof(float)));
    glBindBuffer(GL_ARRAY_BUFFER, iv1); glBufferData(GL_ARRAY_BUFFER, posR.size()*sizeof(float), posR.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0); glVertexAttribDivisor(2, 1);
    glBindBuffer(GL_ARRAY_BUFFER, iv2); glBufferData(GL_ARRAY_BUFFER, phase.size()*sizeof(float), phase.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(3); glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(float), (void*)0); glVertexAttribDivisor(3, 1);
    glBindVertexArray(0);
}

static void build_ground() {
    const int N = 48;
    std::vector<float> v; std::vector<unsigned int> idx;
    float half = 36.0f, step = (half*2.0f)/(float)N;
    for (int z = 0; z <= N; ++z)
        for (int x = 0; x <= N; ++x) {
            float wx = -half + x*step, wz = -half + z*step;
            v.insert(v.end(), {wx, 0.0f, wz, 0.0f, 1.0f, 0.0f});
        }
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            unsigned int i = z*(N+1)+x;
            idx.insert(idx.end(), {i, i+N+1, i+1, i+1, i+N+1, i+N+2});
        }
    gGroundIdxCount = (GLsizei)idx.size();
    GLuint vbo, ebo;
    glGenVertexArrays(1, &gGroundVAO);
    glGenBuffers(1, &vbo); glGenBuffers(1, &ebo);
    glBindVertexArray(gGroundVAO);
    glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, v.size()*sizeof(float), v.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo); glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size()*sizeof(unsigned int), idx.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)(3*sizeof(float)));
    glBindVertexArray(0);
}

static void build_leaves() {
    std::vector<float> s(gLeafCount*4);
    unsigned int seed = 314159u;
    auto rnd = [&]() { seed = seed*1664525u + 1013904223u; return (float)(seed & 0x00FFFFFFu)/(float)0x01000000u; };
    for (int i = 0; i < gLeafCount; ++i) {
        s[i*4+0] = (rnd()*2.0f - 1.0f) * 3.8f;
        s[i*4+1] = 0.0f;
        s[i*4+2] = (rnd()*2.0f - 1.0f) * 3.8f;
        s[i*4+3] = rnd();
    }
    GLuint vbo;
    glGenVertexArrays(1, &gLeafVAO);
    glGenBuffers(1, &vbo);
    glBindVertexArray(gLeafVAO);
    glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, s.size()*sizeof(float), s.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0);
    glBindVertexArray(0);
}

extern "C" {
JNIEXPORT void JNICALL Java_com_animeworld_game_MainActivity_nativeInit(JNIEnv*, jobject) {
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    player_init(&gPlayer);
    gSkyProg = make_prog(SKY_VS, SKY_FS);
    gGroundProg = make_prog(GROUND_VS, GROUND_FS);
    gTrunkProg = make_prog(TRUNK_VS, TRUNK_FS);
    gCanopyProg = make_prog(CANOPY_VS, CANOPY_FS);
    gLeafProg = make_prog(LEAF_VS, LEAF_FS);
    glGenVertexArrays(1, &gSkyVAO);
    build_ground();
    build_tree_trunk();
    build_tree_canopy();
    build_leaves();
    LOGI("Hero Anime Tree initialized (%d canopy puffs)", gPuffCount);
}

JNIEXPORT void JNICALL Java_com_animeworld_game_MainActivity_nativeResize(JNIEnv*, jobject, jint w, jint h) {
    gWidth = (w > 1) ? w : 1; gHeight = (h > 1) ? h : 1;
    glViewport(0, 0, gWidth, gHeight);
}

JNIEXPORT void JNICALL Java_com_animeworld_game_MainActivity_nativeSetInput(JNIEnv*, jobject, jfloat ix, jfloat iz) {
    gInputX = ix; gInputZ = iz;
}

JNIEXPORT void JNICALL Java_com_animeworld_game_MainActivity_nativeStep(JNIEnv*, jobject) {
    const float dt = 1.0f / 60.0f;
    gTime += dt;
    // Drag left/right to orbit smoothly around the Hero Anime Tree (or gentle showcase drift!)
    gOrbitAngle += (fabsf(gInputX) > 0.05f) ? (gInputX * 0.04f) : 0.0028f;

    float camDist = 11.4f;
    Vec3 eye = {sinf(gOrbitAngle) * camDist, 2.55f, cosf(gOrbitAngle) * camDist};
    Vec3 ctr = {0.0f, 3.15f, 0.0f};
    float aspect = (float)gWidth / (float)gHeight;
    Mat4 vp = mat4_mul(mat4_perspective(0.78f, aspect, 0.2f, 120.0f), mat4_lookat(eye, ctr));

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // 1. Anime Sky
    glDepthMask(GL_FALSE);
    glUseProgram(gSkyProg);
    glUniform1f(glGetUniformLocation(gSkyProg, "uTime"), gTime);
    glUniform1f(glGetUniformLocation(gSkyProg, "uAspect"), aspect);
    glBindVertexArray(gSkyVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDepthMask(GL_TRUE);

    // 2. Meadow Ground with Dappled Leaf Shadow
    glUseProgram(gGroundProg);
    glUniformMatrix4fv(glGetUniformLocation(gGroundProg, "uVP"), 1, GL_FALSE, vp.m);
    glUniform3f(glGetUniformLocation(gGroundProg, "uCamPos"), eye.x, eye.y, eye.z);
    glUniform1f(glGetUniformLocation(gGroundProg, "uTime"), gTime);
    glUniform3f(glGetUniformLocation(gGroundProg, "uTreePos"), TREE_POS.x, TREE_POS.y, TREE_POS.z);
    glBindVertexArray(gGroundVAO);
    glDrawElements(GL_TRIANGLES, gGroundIdxCount, GL_UNSIGNED_INT, nullptr);

    // 3. Realistic Anime Trunk, Roots & Branches
    glUseProgram(gTrunkProg);
    glUniformMatrix4fv(glGetUniformLocation(gTrunkProg, "uVP"), 1, GL_FALSE, vp.m);
    glUniform3f(glGetUniformLocation(gTrunkProg, "uCamPos"), eye.x, eye.y, eye.z);
    glBindVertexArray(gTrunkVAO);
    glDrawElements(GL_TRIANGLES, gTrunkIdxCount, GL_UNSIGNED_INT, nullptr);

    // 4. Unified Volumetric Anime Leaf Canopy (1 instanced draw call!)
    glUseProgram(gCanopyProg);
    glUniformMatrix4fv(glGetUniformLocation(gCanopyProg, "uVP"), 1, GL_FALSE, vp.m);
    glUniform1f(glGetUniformLocation(gCanopyProg, "uTime"), gTime);
    glUniform3f(glGetUniformLocation(gCanopyProg, "uCrownCenter"), CROWN_CENTER.x, CROWN_CENTER.y, CROWN_CENTER.z);
    glUniform3f(glGetUniformLocation(gCanopyProg, "uCamPos"), eye.x, eye.y, eye.z);
    glBindVertexArray(gCanopyVAO);
    glDrawElementsInstanced(GL_TRIANGLES, gCanopyIdxCount, GL_UNSIGNED_INT, nullptr, gPuffCount);

    // 5. Drifting Falling Leaves
    glDepthMask(GL_FALSE);
    glUseProgram(gLeafProg);
    glUniformMatrix4fv(glGetUniformLocation(gLeafProg, "uVP"), 1, GL_FALSE, vp.m);
    glUniform1f(glGetUniformLocation(gLeafProg, "uTime"), gTime);
    glUniform3f(glGetUniformLocation(gLeafProg, "uTreePos"), TREE_POS.x, TREE_POS.y, TREE_POS.z);
    glBindVertexArray(gLeafVAO);
    glDrawArrays(GL_POINTS, 0, gLeafCount);
    glDepthMask(GL_TRUE);

    glBindVertexArray(0);
}
}
