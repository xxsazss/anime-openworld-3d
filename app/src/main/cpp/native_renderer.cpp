#include <jni.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <cmath>
#include <vector>
#include "world_core.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "AnimeWorld", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "AnimeWorld", __VA_ARGS__)

struct Mat4 { float m[16]; };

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

static Mat4 mat4_lookat(const float eye[3], const float ctr[3], float rightOut[3]) {
    float fx = ctr[0]-eye[0], fy = ctr[1]-eye[1], fz = ctr[2]-eye[2];
    float fl = sqrtf(fx*fx + fy*fy + fz*fz);
    fx /= fl; fy /= fl; fz /= fl;
    float sx = -fz, sy = 0.0f, sz = fx;
    float sl = sqrtf(sx*sx + sz*sz);
    sx /= sl; sz /= sl;
    rightOut[0] = sx; rightOut[1] = sy; rightOut[2] = sz;
    float ux = sy*fz - sz*fy, uy = sz*fx - sx*fz, uz = sx*fy - sy*fx;
    Mat4 r{};
    r.m[0]=sx; r.m[4]=sy; r.m[8]=sz;
    r.m[1]=ux; r.m[5]=uy; r.m[9]=uz;
    r.m[2]=-fx; r.m[6]=-fy; r.m[10]=-fz;
    r.m[12]=-(sx*eye[0]+sy*eye[1]+sz*eye[2]);
    r.m[13]=-(ux*eye[0]+uy*eye[1]+uz*eye[2]);
    r.m[14]= (fx*eye[0]+fy*eye[1]+fz*eye[2]);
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

// === 1. 2D PAINTED ANIME SKY + PARALLAX DISTANT MOUNTAINS (0 3D triangle cost!) ===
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
uniform float uParallax;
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

    // Calm overcast-sunlit anime sky (matches cool moody hoodie aesthetic)
    vec3 horizon = vec3(0.92, 0.90, 0.84);
    vec3 midSky  = vec3(0.56, 0.72, 0.88);
    vec3 zenith  = vec3(0.24, 0.42, 0.70);
    vec3 col = mix(horizon, midSky, smoothstep(0.0, 0.48, h));
    col = mix(col, zenith, smoothstep(0.38, 1.0, h));

    // Soft sun halo
    vec2 sunPos = vec2(0.76, 0.79);
    float sd = length((uv - sunPos) * vec2(uAspect, 1.0));
    col += vec3(1.0, 0.92, 0.74) * exp(-sd * 3.0) * 0.34;
    col = mix(col, vec3(1.0, 0.99, 0.94), smoothstep(0.045, 0.028, sd));

    // 2D Anime Cumulus Clouds
    if (uv.y > 0.28) {
        vec2 cuv = vec2((uv.x - 0.5) * uAspect / (uv.y + 0.14), 1.0 / (uv.y + 0.14));
        cuv = cuv * 0.72 + vec2(uTime * 0.012 + uParallax * 0.08, 0.0);
        float c = fbm(cuv * 1.35);
        float cloud = smoothstep(0.49, 0.67, c) * smoothstep(0.28, 0.42, uv.y);
        float light = smoothstep(0.46, 0.74, fbm(cuv * 1.35 + vec2(0.11, 0.09)));
        col = mix(col, mix(vec3(0.72, 0.78, 0.86), vec3(0.98, 0.97, 0.94), light), cloud * 0.86);
    }

    // 2D Smart-Cheat Far Mountain Silhouette Layer 1
    float mx1 = uv.x * 2.8 + uParallax * 0.15;
    float m1 = 0.38 + 0.09 * sin(mx1 * 1.7) + 0.045 * sin(mx1 * 4.2 + 1.1);
    if (uv.y < m1) col = mix(col, vec3(0.58, 0.67, 0.74), 0.78);

    // 2D Smart-Cheat Mid Mountain Silhouette Layer 2
    float mx2 = uv.x * 3.6 + uParallax * 0.30;
    float m2 = 0.31 + 0.065 * cos(mx2 * 2.1 + 0.7) + 0.03 * sin(mx2 * 5.0);
    if (uv.y < m2) col = mix(col, vec3(0.38, 0.50, 0.49), 0.85);

    FragColor = vec4(col, 1.0);
})";

// === 2. LIGHTWEIGHT 3D PLAYABLE TERRAIN (focus zone) ===
static const char* TERRAIN_VS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in float aPath;
uniform mat4 uVP;
out vec3 vNormal;
out vec3 vWorldPos;
out float vPath;
void main() {
    vNormal = aNormal;
    vWorldPos = aPos;
    vPath = aPath;
    gl_Position = uVP * vec4(aPos, 1.0);
})";

static const char* TERRAIN_FS = R"(#version 300 es
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
in vec3 vNormal;
in vec3 vWorldPos;
in float vPath;
uniform vec3 uCamPos;
uniform float uTime;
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
    vec3 L = normalize(vec3(0.54, 0.76, 0.36));
    float ndl = dot(N, L) * 0.5 + 0.5;
    float toon = smoothstep(0.30, 0.55, ndl) * 0.65 + smoothstep(0.70, 0.90, ndl) * 0.35;
    float lit = mix(ndl, toon, 0.60);

    float cShadow = smoothstep(0.48, 0.72, vnoise(vWorldPos.xz * 0.06 + vec2(uTime * 0.06, uTime * 0.03)));
    lit *= mix(1.0, 0.76, cShadow);

    float macro = vnoise(vWorldPos.xz * 0.12);
    float micro = vnoise(vWorldPos.xz * 1.5);
    vec3 grass = mix(vec3(0.18, 0.36, 0.24), vec3(0.36, 0.58, 0.28), clamp(macro * 0.7 + vWorldPos.y * 0.12, 0.0, 1.0));
    grass *= (0.90 + 0.15 * micro);

    float slope = 1.0 - clamp(N.y, 0.0, 1.0);
    float rockMask = smoothstep(0.16, 0.34, slope);
    vec3 base = mix(grass, vec3(0.44, 0.44, 0.42), rockMask);

    vec3 pathCol = mix(vec3(0.54, 0.46, 0.36), vec3(0.70, 0.62, 0.50), micro);
    base = mix(base, pathCol, clamp(vPath, 0.0, 1.0) * 0.90 * (1.0 - rockMask));

    vec3 col = base * mix(vec3(0.36, 0.46, 0.58), vec3(1.04, 0.98, 0.88), lit);
    float dist = length(vWorldPos - uCamPos);
    float fog = smoothstep(14.0, 52.0, dist);
    FragColor = vec4(mix(col, vec3(0.76, 0.82, 0.84), fog), 1.0);
})";

// === 3. 2.5D CAMERA-FACING BILLBOARD GRASS (ONLY 2 triangles per tuft!) ===
static const char* BB_VS = R"(#version 300 es
layout(location=0) in vec2 aCorner;     // x in [-0.5, 0.5], y in [0, 1]
layout(location=1) in vec4 aInstPosS;   // x, y, z, scale
layout(location=2) in vec2 aInstYawP;   // unused_rot, phase
uniform mat4 uVP;
uniform vec3 uCamRight;
uniform float uTime;
out vec2 vUV;
out vec3 vWorldPos;
out float vTint;
void main() {
    float sway = sin(uTime * 2.0 + aInstYawP.y + aInstPosS.x * 0.3) * 0.14 * aCorner.y * aCorner.y;
    vec3 pos = aInstPosS.xyz
             + uCamRight * (aCorner.x * aInstPosS.w * 1.15 + sway)
             + vec3(0.0, aCorner.y * aInstPosS.w * 1.05, 0.0);
    vUV = vec2(aCorner.x + 0.5, aCorner.y);
    vWorldPos = pos;
    vTint = fract(aInstYawP.y * 2.71);
    gl_Position = uVP * vec4(pos, 1.0);
})";

static const char* BB_FS = R"(#version 300 es
precision mediump float;
in vec2 vUV;
in vec3 vWorldPos;
in float vTint;
uniform vec3 uCamPos;
out vec4 FragColor;
void main() {
    // Procedural 2D 3-blade anime grass cutout (zero texture!)
    float b1 = smoothstep(0.11, 0.05, abs(vUV.x - 0.25 - (vUV.y * 0.06)));
    float b2 = smoothstep(0.12, 0.05, abs(vUV.x - 0.50));
    float b3 = smoothstep(0.11, 0.05, abs(vUV.x - 0.75 + (vUV.y * 0.06)));
    float mask = max(b1 * step(vUV.y, 0.80), max(b2 * step(vUV.y, 0.98), b3 * step(vUV.y, 0.76)));
    // Taper blade widths toward tips
    float taper = 1.0 - vUV.y * 0.85;
    if (mask < (0.42 + (1.0 - taper) * 0.18)) discard;

    vec3 col = mix(vec3(0.15, 0.32, 0.20), vec3(0.42, 0.68, 0.30), vUV.y);
    if (vTint > 0.88) col = mix(col, vec3(0.95, 0.90, 0.68), smoothstep(0.65, 0.98, vUV.y));
    float fog = smoothstep(14.0, 52.0, length(vWorldPos - uCamPos));
    FragColor = vec4(mix(col, vec3(0.76, 0.82, 0.84), fog), 1.0);
})";

// === 4. REAL 3D HOODED ANIME PROTAGONIST (full focus!) ===
static const char* CHAR_VS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
uniform mat4 uVP;
uniform vec3 uPivot;
uniform float uYaw;
uniform vec3 uLocalOffset;
uniform vec3 uScale;
uniform float uPitch;
uniform float uRoll;
uniform float uOutline;
out vec3 vNormal;
out vec3 vWorldPos;
void main() {
    vec3 p = aPos * uScale + normalize(aNormal) * uOutline;
    float cr = cos(uRoll), sr = sin(uRoll);
    vec3 p1 = vec3(cr*p.x - sr*p.y, sr*p.x + cr*p.y, p.z);
    float cp = cos(uPitch), sp = sin(uPitch);
    vec3 p2 = vec3(p1.x, cp*p1.y - sp*p1.z, sp*p1.y + cp*p1.z) + uLocalOffset;
    float cy = cos(uYaw), sy = sin(uYaw);
    vec3 r = vec3(cy*p2.x + sy*p2.z, p2.y, -sy*p2.x + cy*p2.z);

    vec3 n1 = vec3(cr*aNormal.x - sr*aNormal.y, sr*aNormal.x + cr*aNormal.y, aNormal.z);
    vec3 n2 = vec3(n1.x, cp*n1.y - sp*n1.z, sp*n1.y + cp*n1.z);
    vNormal = vec3(cy*n2.x + sy*n2.z, n2.y, -sy*n2.x + cy*n2.z);
    vWorldPos = r + uPivot;
    gl_Position = uVP * vec4(vWorldPos, 1.0);
})";

static const char* CHAR_FS = R"(#version 300 es
precision mediump float;
in vec3 vNormal;
in vec3 vWorldPos;
uniform vec3 uColor;
uniform vec3 uCamPos;
uniform float uMode; // 0=anime cel, 1=unlit/eyes/shadow, 2=ink outline
out vec4 FragColor;
void main() {
    if (uMode > 1.5) { FragColor = vec4(0.11, 0.08, 0.10, 1.0); return; }
    if (uMode > 0.5) { FragColor = vec4(uColor, 1.0); return; }
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 L = normalize(vec3(0.54, 0.76, 0.36));
    float ndl = smoothstep(0.0, 0.24, dot(N, L));
    float rim = smoothstep(0.50, 0.88, 1.0 - max(dot(N, V), 0.0));
    vec3 col = uColor * mix(vec3(0.56, 0.54, 0.62), vec3(1.06, 1.02, 0.96), ndl);
    col += vec3(0.95, 0.90, 0.80) * rim * 0.28;
    FragColor = vec4(col, 1.0);
})";

struct Mesh { GLuint vao = 0; GLsizei idxCount = 0; };
static Mesh gSphere, gCyl, gBox;
static GLuint gSkyProg=0, gTerrainProg=0, gBBProg=0, gCharProg=0;
static GLuint gSkyVAO=0, gTerrainVAO=0, gBBVAO=0;
static GLsizei gTerrainIdxCount=0;
static int gGrassCount=0, gWidth=1, gHeight=1;
static PlayerState gPlayer;
static float gInputX=0, gInputZ=0, gCamX=0, gCamY=2.9f, gCamZ=4.9f, gTime=0;
static float gCamRight[3] = {1.0f, 0.0f, 0.0f};

static Mesh upload_mesh(const std::vector<float>& v, const std::vector<unsigned int>& idx) {
    Mesh m; m.idxCount = (GLsizei)idx.size();
    GLuint vbo, ebo;
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &vbo); glGenBuffers(1, &ebo);
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, v.size()*sizeof(float), v.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo); glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size()*sizeof(unsigned int), idx.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)(3*sizeof(float)));
    glBindVertexArray(0);
    return m;
}

static Mesh make_sphere(int seg=14, int rings=10) {
    std::vector<float> v; std::vector<unsigned int> idx;
    for (int r = 0; r <= rings; ++r) {
        float phi = 3.14159265f * (float)r / (float)rings;
        float sy = cosf(phi), sr = sinf(phi);
        for (int s = 0; s <= seg; ++s) {
            float th = 6.2831853f * (float)s / (float)seg;
            float sx = sr * cosf(th), sz = sr * sinf(th);
            v.insert(v.end(), {sx*0.5f, sy*0.5f, sz*0.5f, sx, sy, sz});
        }
    }
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < seg; ++s) {
            unsigned int a = r*(seg+1)+s, b = a+seg+1;
            idx.insert(idx.end(), {a, b, a+1, a+1, b, b+1});
        }
    return upload_mesh(v, idx);
}

static Mesh make_cyl(int seg=12) {
    std::vector<float> v; std::vector<unsigned int> idx;
    for (int i = 0; i <= seg; ++i) {
        float a = 6.2831853f * (float)i / (float)seg;
        float cx = cosf(a), cz = sinf(a);
        v.insert(v.end(), {cx*0.5f, 0.0f, cz*0.5f, cx, 0.0f, cz});
        v.insert(v.end(), {cx*0.44f, 1.0f, cz*0.44f, cx, 0.08f, cz});
    }
    for (int i = 0; i < seg; ++i) {
        unsigned int a = i*2, b = a+1, c = a+2, d = a+3;
        idx.insert(idx.end(), {a, c, b, b, c, d});
    }
    return upload_mesh(v, idx);
}

static Mesh make_box() {
    const std::vector<float> v = {
        -0.5f,0, 0.5f, 0,0,1,  0.5f,0, 0.5f, 0,0,1,  0.5f,1, 0.5f, 0,0,1, -0.5f,1, 0.5f, 0,0,1,
         0.5f,0,-0.5f, 0,0,-1,-0.5f,0,-0.5f, 0,0,-1,-0.5f,1,-0.5f, 0,0,-1, 0.5f,1,-0.5f, 0,0,-1,
        -0.5f,0,-0.5f,-1,0,0, -0.5f,0, 0.5f,-1,0,0, -0.5f,1, 0.5f,-1,0,0, -0.5f,1,-0.5f,-1,0,0,
         0.5f,0, 0.5f, 1,0,0,  0.5f,0,-0.5f, 1,0,0,  0.5f,1,-0.5f, 1,0,0,  0.5f,1, 0.5f, 1,0,0,
        -0.5f,1, 0.5f, 0,1,0,  0.5f,1, 0.5f, 0,1,0,  0.5f,1,-0.5f, 0,1,0, -0.5f,1,-0.5f, 0,1,0,
    };
    const std::vector<unsigned int> idx = {0,1,2,0,2,3, 4,5,6,4,6,7, 8,9,10,8,10,11, 12,13,14,12,14,15, 16,17,18,16,18,19};
    return upload_mesh(v, idx);
}

static void build_terrain() {
    const int N = 76; // Lighter grid for lowest-end phones
    std::vector<float> v; std::vector<unsigned int> idx;
    v.reserve((N+1)*(N+1)*7);
    float step = (WORLD_HALF_SIZE * 2.0f) / (float)N;
    for (int z = 0; z <= N; ++z)
        for (int x = 0; x <= N; ++x) {
            float wx = -WORLD_HALF_SIZE + x * step, wz = -WORLD_HALF_SIZE + z * step;
            float wy = world_height(wx, wz);
            float nx = world_height(wx-0.4f, wz) - world_height(wx+0.4f, wz);
            float nz = world_height(wx, wz-0.4f) - world_height(wx, wz+0.4f);
            float nl = sqrtf(nx*nx + 0.64f + nz*nz);
            v.insert(v.end(), {wx, wy, wz, nx/nl, 0.8f/nl, nz/nl, world_path_mask(wx, wz)});
        }
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            unsigned int i = z*(N+1)+x;
            idx.insert(idx.end(), {i, i+N+1, i+1, i+1, i+N+1, i+N+2});
        }
    gTerrainIdxCount = (GLsizei)idx.size();
    GLuint vbo, ebo;
    glGenVertexArrays(1, &gTerrainVAO);
    glGenBuffers(1, &vbo); glGenBuffers(1, &ebo);
    glBindVertexArray(gTerrainVAO);
    glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, v.size()*sizeof(float), v.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo); glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size()*sizeof(unsigned int), idx.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 7*sizeof(float), (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 7*sizeof(float), (void*)(3*sizeof(float)));
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 7*sizeof(float), (void*)(6*sizeof(float)));
    glBindVertexArray(0);
}

static void build_billboard_grass() {
    const float quad[] = {-0.5f,0.0f, 0.5f,0.0f, -0.5f,1.0f, 0.5f,1.0f};
    GrassTuft raw[MAX_GRASS_TUFTS];
    gGrassCount = world_generate_grass(raw, MAX_GRASS_TUFTS);
    std::vector<float> posS(gGrassCount*4), yawP(gGrassCount*2);
    for (int i = 0; i < gGrassCount; ++i) {
        posS[i*4+0]=raw[i].x; posS[i*4+1]=raw[i].y-0.02f; posS[i*4+2]=raw[i].z; posS[i*4+3]=raw[i].scale;
        yawP[i*2+0]=raw[i].yaw; yawP[i*2+1]=raw[i].phase;
    }
    GLuint vbo, iv1, iv2;
    glGenVertexArrays(1, &gBBVAO);
    glGenBuffers(1, &vbo); glGenBuffers(1, &iv1); glGenBuffers(1, &iv2);
    glBindVertexArray(gBBVAO);
    glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2*sizeof(float), (void*)0);
    glBindBuffer(GL_ARRAY_BUFFER, iv1); glBufferData(GL_ARRAY_BUFFER, posS.size()*sizeof(float), posS.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0); glVertexAttribDivisor(1, 1);
    glBindBuffer(GL_ARRAY_BUFFER, iv2); glBufferData(GL_ARRAY_BUFFER, yawP.size()*sizeof(float), yawP.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 2*sizeof(float), (void*)0); glVertexAttribDivisor(2, 1);
    glBindVertexArray(0);
}

static void draw_part(const Mesh& mesh, const Mat4& vp, float lx, float ly, float lz,
                      float sx, float sy, float sz, float r, float g, float b,
                      float pitch=0.0f, float roll=0.0f, float outline=0.016f, float mode=0.0f) {
    glUniformMatrix4fv(glGetUniformLocation(gCharProg, "uVP"), 1, GL_FALSE, vp.m);
    glUniform3f(glGetUniformLocation(gCharProg, "uPivot"), gPlayer.x, gPlayer.y, gPlayer.z);
    glUniform1f(glGetUniformLocation(gCharProg, "uYaw"), gPlayer.yaw);
    glUniform3f(glGetUniformLocation(gCharProg, "uLocalOffset"), lx, ly, lz);
    glUniform3f(glGetUniformLocation(gCharProg, "uScale"), sx, sy, sz);
    glUniform1f(glGetUniformLocation(gCharProg, "uPitch"), pitch);
    glUniform1f(glGetUniformLocation(gCharProg, "uRoll"), roll);
    glUniform3f(glGetUniformLocation(gCharProg, "uColor"), r, g, b);
    glUniform3f(glGetUniformLocation(gCharProg, "uCamPos"), gCamX, gCamY, gCamZ);

    glBindVertexArray(mesh.vao);
    if (outline > 0.0f && mode < 0.5f) {
        glEnable(GL_CULL_FACE);
        glCullFace(GL_FRONT);
        glUniform1f(glGetUniformLocation(gCharProg, "uOutline"), outline);
        glUniform1f(glGetUniformLocation(gCharProg, "uMode"), 2.0f);
        glDrawElements(GL_TRIANGLES, mesh.idxCount, GL_UNSIGNED_INT, nullptr);
        glDisable(GL_CULL_FACE);
    }
    glUniform1f(glGetUniformLocation(gCharProg, "uOutline"), 0.0f);
    glUniform1f(glGetUniformLocation(gCharProg, "uMode"), mode);
    glDrawElements(GL_TRIANGLES, mesh.idxCount, GL_UNSIGNED_INT, nullptr);
}

extern "C" {
JNIEXPORT void JNICALL Java_com_animeworld_game_MainActivity_nativeInit(JNIEnv*, jobject) {
    glEnable(GL_DEPTH_TEST);
    player_init(&gPlayer);
    gPlayer.yaw = 0.0f; // Face camera cleanly at spawn so hoodie & bangs shine!
    gSkyProg = make_prog(SKY_VS, SKY_FS);
    gTerrainProg = make_prog(TERRAIN_VS, TERRAIN_FS);
    gBBProg = make_prog(BB_VS, BB_FS);
    gCharProg = make_prog(CHAR_VS, CHAR_FS);
    glGenVertexArrays(1, &gSkyVAO);
    gSphere = make_sphere();
    gCyl = make_cyl();
    gBox = make_box();
    build_terrain();
    build_billboard_grass();
    LOGI("Hybrid 2D/2.5D/3D Anime World with Hooded Protagonist initialized");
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
    player_update(&gPlayer, gInputX, gInputZ, dt);

    gCamX += (gPlayer.x - gCamX) * 0.11f;
    gCamY += ((gPlayer.y + 2.3f) - gCamY) * 0.11f;
    gCamZ += ((gPlayer.z + 4.3f) - gCamZ) * 0.11f;

    float aspect = (float)gWidth / (float)gHeight;
    float eye[3] = {gCamX, gCamY, gCamZ};
    float ctr[3] = {gPlayer.x, gPlayer.y + 1.05f, gPlayer.z};
    Mat4 vp = mat4_mul(mat4_perspective(0.76f, aspect, 0.2f, 120.0f), mat4_lookat(eye, ctr, gCamRight));

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // 1. 2D Sky + Parallax Mountains (cheapest possible background!)
    glDepthMask(GL_FALSE);
    glUseProgram(gSkyProg);
    glUniform1f(glGetUniformLocation(gSkyProg, "uTime"), gTime);
    glUniform1f(glGetUniformLocation(gSkyProg, "uAspect"), aspect);
    glUniform1f(glGetUniformLocation(gSkyProg, "uParallax"), gCamX * 0.12f);
    glBindVertexArray(gSkyVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDepthMask(GL_TRUE);

    // 2. Lightweight 3D Playable Terrain
    glUseProgram(gTerrainProg);
    glUniformMatrix4fv(glGetUniformLocation(gTerrainProg, "uVP"), 1, GL_FALSE, vp.m);
    glUniform3f(glGetUniformLocation(gTerrainProg, "uCamPos"), gCamX, gCamY, gCamZ);
    glUniform1f(glGetUniformLocation(gTerrainProg, "uTime"), gTime);
    glBindVertexArray(gTerrainVAO);
    glDrawElements(GL_TRIANGLES, gTerrainIdxCount, GL_UNSIGNED_INT, nullptr);

    // 3. 2.5D Camera-Facing Grass Billboards (2 tris each!)
    glUseProgram(gBBProg);
    glUniformMatrix4fv(glGetUniformLocation(gBBProg, "uVP"), 1, GL_FALSE, vp.m);
    glUniform3f(glGetUniformLocation(gBBProg, "uCamRight"), gCamRight[0], gCamRight[1], gCamRight[2]);
    glUniform1f(glGetUniformLocation(gBBProg, "uTime"), gTime);
    glUniform3f(glGetUniformLocation(gBBProg, "uCamPos"), gCamX, gCamY, gCamZ);
    glBindVertexArray(gBBVAO);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, gGrassCount);

    // 4. REAL 3D HOODED ANIME PROTAGONIST (inspired by reference screenshot)
    float m = gPlayer.move_amount;
    float swing = sinf(gPlayer.walk_cycle) * 0.50f * m;
    float bob = fabsf(sinf(gPlayer.walk_cycle)) * 0.055f * m + sinf(gTime * 2.0f) * 0.010f;

    // Color palette matched to screenshot
    const float H_R=0.39f, H_G=0.22f, H_B=0.26f; // Muted burgundy/maroon hoodie
    const float S_R=0.14f, S_G=0.07f, S_B=0.09f; // Dark hoodie cross-stripe & zipper
    const float C_R=0.58f, C_G=0.20f, C_B=0.23f; // Crimson inner shirt
    const float K_R=0.90f, K_G=0.85f, K_B=0.73f; // Pale warm anime skin
    const float B_R=0.11f, B_G=0.10f, B_B=0.12f; // Sharp dark charcoal hair

    glUseProgram(gCharProg);
    // Soft ground contact shadow
    draw_mesh_shadow:;
    draw_part(gSphere, vp, 0.0f, 0.02f, 0.0f, 0.62f, 0.025f, 0.62f, 0.14f, 0.22f, 0.20f, 0.0f, 0.0f, 0.0f, 1.0f);

    // Dark charcoal trousers & boots
    draw_part(gSphere, vp,-0.095f, 0.07f+bob*0.2f, 0.03f, 0.12f, 0.10f, 0.18f, 0.14f, 0.13f, 0.15f, swing, 0.0f, 0.012f);
    draw_part(gSphere, vp, 0.095f, 0.07f+bob*0.2f, 0.03f, 0.12f, 0.10f, 0.18f, 0.14f, 0.13f, 0.15f,-swing, 0.0f, 0.012f);
    draw_part(gCyl,    vp,-0.095f, 0.08f+bob*0.2f, 0.0f,  0.12f, 0.40f, 0.13f, 0.16f, 0.16f, 0.20f, swing, 0.0f, 0.014f);
    draw_part(gCyl,    vp, 0.095f, 0.08f+bob*0.2f, 0.0f,  0.12f, 0.40f, 0.13f, 0.16f, 0.16f, 0.20f,-swing, 0.0f, 0.014f);

    // Burgundy zip-up hoodie torso (slim relaxed silhouette)
    draw_part(gCyl,    vp, 0.0f, 0.42f+bob, 0.0f, 0.44f, 0.62f, 0.28f, H_R, H_G, H_B, 0.0f, 0.0f, 0.018f);
    // Hoodie chest dark cross-stripe & vertical zipper seam (exact signature look!)
    draw_part(gBox,    vp, 0.0f, 0.72f+bob, 0.125f, 0.43f, 0.038f, 0.03f, S_R, S_G, S_B, 0.0f, 0.0f, 0.0f, 1.0f);
    draw_part(gBox,    vp, 0.0f, 0.44f+bob, 0.132f, 0.032f, 0.50f, 0.025f, S_R, S_G, S_B, 0.0f, 0.0f, 0.0f, 1.0f);
    // Crimson inner undershirt peeking at collar
    draw_part(gBox,    vp, 0.0f, 0.90f+bob, 0.118f, 0.14f, 0.16f, 0.04f, C_R, C_G, C_B, 0.0f, 0.0f, 0.0f, 1.0f);

    // Relaxed sleeves angled slightly inward (hands in pockets vibe when idle!)
    float armAngle = (m > 0.1f) ? swing * 0.55f : -0.14f;
    draw_part(gCyl,    vp,-0.23f, 0.48f+bob, 0.02f, 0.14f, 0.52f, 0.14f, H_R, H_G, H_B, -armAngle, 0.14f, 0.015f);
    draw_part(gCyl,    vp, 0.23f, 0.48f+bob, 0.02f, 0.14f, 0.52f, 0.14f, H_R, H_G, H_B,  armAngle,-0.14f, 0.015f);

    // White hoodie drawstrings hanging down both sides of collar
    draw_part(gBox,    vp,-0.085f, 0.80f+bob, 0.145f, 0.018f, 0.24f, 0.018f, 0.92f, 0.90f, 0.88f, 0.0f, 0.05f, 0.0f, 1.0f);
    draw_part(gBox,    vp, 0.085f, 0.80f+bob, 0.145f, 0.018f, 0.22f, 0.018f, 0.92f, 0.90f, 0.88f, 0.0f,-0.04f, 0.0f, 1.0f);

    // Neck + calm pale anime face
    draw_part(gCyl,    vp, 0.0f, 1.00f+bob, 0.01f, 0.13f, 0.13f, 0.13f, K_R, K_G, K_B, 0.0f, 0.0f, 0.010f);
    draw_part(gSphere, vp, 0.0f, 1.24f+bob, 0.02f, 0.34f, 0.36f, 0.32f, K_R, K_G, K_B, 0.0f, 0.0f, 0.014f);

    // Cool sharp anime eyes (calm dark grey-brown iris + subtle upper lid line)
    draw_part(gBox,    vp,-0.072f, 1.21f+bob, 0.168f, 0.068f, 0.036f, 0.02f, 0.24f, 0.22f, 0.22f, 0.0f, 0.06f, 0.0f, 1.0f);
    draw_part(gBox,    vp, 0.072f, 1.21f+bob, 0.168f, 0.068f, 0.036f, 0.02f, 0.24f, 0.22f, 0.22f, 0.0f,-0.06f, 0.0f, 1.0f);
    draw_part(gBox,    vp,-0.072f, 1.242f+bob,0.172f, 0.078f, 0.014f, 0.02f, 0.08f, 0.07f, 0.08f, 0.0f, 0.08f, 0.0f, 1.0f);
    draw_part(gBox,    vp, 0.072f, 1.242f+bob,0.172f, 0.078f, 0.014f, 0.02f, 0.08f, 0.07f, 0.08f, 0.0f,-0.08f, 0.0f, 1.0f);
    // Subtle neutral mouth line
    draw_part(gBox,    vp, 0.0f,   1.145f+bob,0.165f, 0.065f, 0.012f, 0.02f, 0.32f, 0.22f, 0.22f, 0.0f, 0.0f,  0.0f, 1.0f);

    // Sharp spiky dark charcoal anime hair bangs sweeping across forehead
    draw_part(gSphere, vp, 0.0f,  1.33f+bob, 0.00f, 0.39f, 0.22f, 0.36f, B_R, B_G, B_B, 0.0f, 0.0f, 0.010f);
    draw_part(gBox,    vp,-0.09f, 1.20f+bob, 0.145f, 0.07f, 0.18f, 0.05f, B_R, B_G, B_B, 0.0f, 0.22f, 0.0f, 1.0f);
    draw_part(gBox,    vp, 0.01f, 1.19f+bob, 0.155f, 0.07f, 0.19f, 0.05f, B_R, B_G, B_B, 0.0f,-0.28f, 0.0f, 1.0f);
    draw_part(gBox,    vp, 0.10f, 1.22f+bob, 0.142f, 0.07f, 0.15f, 0.05f, B_R, B_G, B_B, 0.0f,-0.32f, 0.0f, 1.0f);

    // HOOD UP (iconic oversized maroon hood shell + dark interior framing face!)
    draw_part(gSphere, vp, 0.0f, 1.30f+bob,-0.08f, 0.56f, 0.58f, 0.54f, H_R, H_G, H_B, 0.0f, 0.0f, 0.022f);
    draw_part(gSphere, vp, 0.0f, 1.26f+bob,-0.02f, 0.45f, 0.44f, 0.36f, S_R, S_G, S_B, 0.0f, 0.0f, 0.0f, 1.0f);

    glBindVertexArray(0);
}
}
