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

static Mat4 mat4_lookat(const float eye[3], const float ctr[3]) {
    float fx = ctr[0]-eye[0], fy = ctr[1]-eye[1], fz = ctr[2]-eye[2];
    float fl = sqrtf(fx*fx + fy*fy + fz*fz);
    fx /= fl; fy /= fl; fz /= fl;
    float sx = -fz, sy = 0.0f, sz = fx;
    float sl = sqrtf(sx*sx + sz*sz);
    sx /= sl; sz /= sl;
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

// 1. Anime Sky Dome (Sun + Dual Halo + Layered Cumulus Clouds)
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
float fbm(vec2 p) {
    return vnoise(p)*0.56 + vnoise(p*2.07)*0.29 + vnoise(p*4.13)*0.15;
}

void main() {
    vec2 uv = vUV;
    float h = clamp(uv.y * 1.12, 0.0, 1.0);

    vec3 horizon = vec3(0.96, 0.92, 0.82);
    vec3 lowerSky = vec3(0.62, 0.84, 0.97);
    vec3 midSky = vec3(0.30, 0.65, 0.94);
    vec3 zenith = vec3(0.11, 0.36, 0.78);
    vec3 col = mix(horizon, lowerSky, smoothstep(0.0, 0.24, h));
    col = mix(col, midSky, smoothstep(0.18, 0.55, h));
    col = mix(col, zenith, smoothstep(0.45, 1.0, h));

    // Sun disc + dual Mie glow
    vec2 sunPos = vec2(0.76, 0.77);
    float sd = length((uv - sunPos) * vec2(uAspect, 1.0));
    col += vec3(1.0, 0.86, 0.58) * exp(-sd * 2.4) * 0.34;
    col += vec3(1.0, 0.95, 0.78) * exp(-sd * 8.5) * 0.55;
    col = mix(col, vec3(1.0, 0.99, 0.92), smoothstep(0.046, 0.030, sd));

    // Layered Ghibli cumulus clouds
    if (uv.y > 0.16) {
        vec2 cuv = vec2((uv.x - 0.5) * uAspect / (uv.y + 0.16), 1.0 / (uv.y + 0.16));
        cuv = cuv * 0.72 + vec2(uTime * 0.015, 0.0);
        float baseC = fbm(cuv * 1.35);
        float cloud = smoothstep(0.49, 0.66, baseC) * smoothstep(0.16, 0.34, uv.y);
        float rimC = smoothstep(0.45, 0.74, fbm(cuv * 1.35 + vec2(0.12, 0.09)));
        vec3 shadowCol = vec3(0.68, 0.78, 0.92);
        vec3 litCol = vec3(1.0, 0.985, 0.94);
        vec3 cloudCol = mix(shadowCol, litCol, rimC);
        col = mix(col, cloudCol, cloud * 0.90);
    }

    FragColor = vec4(col, 1.0);
})";

// 2. Sculpted Anime-Realistic Terrain (Cel + Soft Light + Rock Slope + Path + Cloud Shadows)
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
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 L = normalize(vec3(0.56, 0.72, 0.40));

    // Hybrid anime cel-shaded + soft realistic falloff
    float ndl = dot(N, L) * 0.5 + 0.5;
    float toon = smoothstep(0.30, 0.54, ndl) * 0.62 + smoothstep(0.68, 0.88, ndl) * 0.38;
    float lit = mix(ndl, toon, 0.64);

    // Drifting cloud shadows across the valley
    float cShadow = smoothstep(0.48, 0.72, vnoise(vWorldPos.xz * 0.06 + vec2(uTime * 0.08, uTime * 0.035)));
    lit *= mix(1.0, 0.72, cShadow);

    // Lush meadow variation
    float macro = vnoise(vWorldPos.xz * 0.11);
    float micro = vnoise(vWorldPos.xz * 1.55);
    vec3 grassDeep = vec3(0.14, 0.40, 0.22);
    vec3 grassBright = vec3(0.44, 0.74, 0.26);
    vec3 grass = mix(grassDeep, grassBright, clamp(macro * 0.72 + vWorldPos.y * 0.12, 0.0, 1.0));
    grass *= (0.90 + 0.16 * micro);

    // Slope-based warm granite rock on steep hill flanks
    float slope = 1.0 - clamp(N.y, 0.0, 1.0);
    float rockMask = smoothstep(0.16, 0.34, slope);
    vec3 rockCol = mix(vec3(0.42, 0.43, 0.40), vec3(0.62, 0.59, 0.52), micro);
    vec3 base = mix(grass, rockCol, rockMask);

    // Winding warm footpath
    vec3 dirtCol = mix(vec3(0.64, 0.51, 0.34), vec3(0.84, 0.72, 0.52), micro);
    base = mix(base, dirtCol, clamp(vPath, 0.0, 1.0) * 0.92 * (1.0 - rockMask));

    // Anime color grading: cool sky shadows + warm golden sunlight
    vec3 col = base * mix(vec3(0.28, 0.45, 0.60), vec3(1.06, 0.98, 0.84), lit);

    // Subtle sunlit rim sheen on hills
    float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0) * max(dot(-V, L), 0.0);
    col += vec3(0.96, 0.90, 0.58) * rim * 0.22;

    // Horizon-matched atmospheric haze
    float dist = length(vWorldPos - uCamPos);
    float fog = smoothstep(16.0, 60.0, dist);
    vec3 fogCol = vec3(0.80, 0.89, 0.91);
    FragColor = vec4(mix(col, fogCol, fog), 1.0);
})";

// 3. Instanced Swaying Grass Tufts (1 GPU draw call!)
static const char* GRASS_VS = R"(#version 300 es
layout(location=0) in vec3 aLocal;
layout(location=1) in vec4 aInstPosS;   // x, y, z, scale
layout(location=2) in vec2 aInstYawP;   // yaw, phase
uniform mat4 uVP;
uniform float uTime;
out float vTip;
out vec3 vWorldPos;
void main() {
    float c = cos(aInstYawP.x), s = sin(aInstYawP.x);
    vec3 p = aLocal * aInstPosS.w;
    float tip = clamp(aLocal.y, 0.0, 1.0);
    float wave = sin(uTime * 2.1 + aInstYawP.y + aInstPosS.x * 0.25) * 0.14 * tip * tip;
    vec3 r = vec3(c*p.x + s*p.z + wave, p.y, -s*p.x + c*p.z + wave * 0.4);
    vWorldPos = r + aInstPosS.xyz;
    vTip = tip;
    gl_Position = uVP * vec4(vWorldPos, 1.0);
})";

static const char* GRASS_FS = R"(#version 300 es
precision mediump float;
in float vTip;
in vec3 vWorldPos;
uniform vec3 uCamPos;
out vec4 FragColor;
void main() {
    vec3 root = vec3(0.14, 0.36, 0.16);
    vec3 tipCol = vec3(0.56, 0.84, 0.30);
    vec3 col = mix(root, tipCol, vTip);
    float dist = length(vWorldPos - uCamPos);
    float fog = smoothstep(16.0, 60.0, dist);
    FragColor = vec4(mix(col, vec3(0.80, 0.89, 0.91), fog), 1.0);
})";

// 4. Stylized Anime Character Shader (Fresnel Rim Light)
static const char* CHAR_VS = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
uniform mat4 uVP;
uniform vec3 uPivot;
uniform float uYaw;
uniform vec3 uLocalOffset;
uniform vec3 uScale;
uniform float uPitch;
out vec3 vNormal;
out vec3 vWorldPos;
void main() {
    vec3 p = aPos * uScale;
    float cp = cos(uPitch), sp = sin(uPitch);
    vec3 pr = vec3(p.x, cp*p.y - sp*p.z, sp*p.y + cp*p.z) + uLocalOffset;
    float cy = cos(uYaw), sy = sin(uYaw);
    vec3 r = vec3(cy*pr.x + sy*pr.z, pr.y, -sy*pr.x + cy*pr.z);
    vec3 nr = vec3(aNormal.x, cp*aNormal.y - sp*aNormal.z, sp*aNormal.y + cp*aNormal.z);
    vNormal = vec3(cy*nr.x + sy*nr.z, nr.y, -sy*nr.x + cy*nr.z);
    vWorldPos = r + uPivot;
    gl_Position = uVP * vec4(vWorldPos, 1.0);
})";

static const char* CHAR_FS = R"(#version 300 es
precision mediump float;
in vec3 vNormal;
in vec3 vWorldPos;
uniform vec3 uColor;
uniform vec3 uCamPos;
uniform float uUnlit;
out vec4 FragColor;
void main() {
    if (uUnlit > 0.5) { FragColor = vec4(uColor, 1.0); return; }
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 L = normalize(vec3(0.56, 0.72, 0.40));
    float ndl = smoothstep(0.0, 0.35, dot(N, L));
    float rim = smoothstep(0.42, 0.86, 1.0 - max(dot(N, V), 0.0));
    vec3 col = uColor * mix(vec3(0.46, 0.56, 0.70), vec3(1.06, 1.0, 0.92), ndl);
    col += vec3(1.0, 0.92, 0.72) * rim * 0.42;
    FragColor = vec4(col, 1.0);
})";

static GLuint gSkyProg=0, gTerrainProg=0, gGrassProg=0, gCharProg=0;
static GLuint gSkyVAO=0, gTerrainVAO=0, gGrassVAO=0, gBoxVAO=0;
static GLsizei gTerrainIdxCount=0, gGrassVertCount=0;
static int gGrassCount=0, gWidth=1, gHeight=1;
static PlayerState gPlayer;
static float gInputX=0, gInputZ=0, gCamX=0, gCamY=4.8f, gCamZ=9.4f, gTime=0;

static void build_terrain() {
    const int N = 112;
    std::vector<float> v;
    std::vector<unsigned int> idx;
    v.reserve((N+1)*(N+1)*7);
    float step = (WORLD_HALF_SIZE * 2.0f) / (float)N;
    for (int z = 0; z <= N; ++z) {
        for (int x = 0; x <= N; ++x) {
            float wx = -WORLD_HALF_SIZE + x * step;
            float wz = -WORLD_HALF_SIZE + z * step;
            float wy = world_height(wx, wz);
            float nx = world_height(wx-0.35f, wz) - world_height(wx+0.35f, wz);
            float ny = 0.7f;
            float nz = world_height(wx, wz-0.35f) - world_height(wx, wz+0.35f);
            float nl = sqrtf(nx*nx + ny*ny + nz*nz);
            v.insert(v.end(), {wx, wy, wz, nx/nl, ny/nl, nz/nl, world_path_mask(wx, wz)});
        }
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

static void build_grass() {
    // 3 crossed low-poly grass blades per tuft (9 verts)
    const float blades[] = {
        -0.24f,0, 0.00f,  0.00f,0, 0.00f, -0.10f,1.0f, 0.08f,
         0.00f,0, 0.00f,  0.26f,0, 0.05f,  0.14f,0.88f, 0.12f,
        -0.06f,0,-0.22f,  0.08f,0, 0.22f,  0.04f,0.95f,-0.08f
    };
    gGrassVertCount = 9;
    GrassTuft raw[MAX_GRASS_TUFTS];
    gGrassCount = world_generate_grass(raw, MAX_GRASS_TUFTS);
    std::vector<float> posS(gGrassCount*4), yawP(gGrassCount*2);
    for (int i = 0; i < gGrassCount; ++i) {
        posS[i*4+0]=raw[i].x; posS[i*4+1]=raw[i].y-0.02f; posS[i*4+2]=raw[i].z; posS[i*4+3]=raw[i].scale;
        yawP[i*2+0]=raw[i].yaw; yawP[i*2+1]=raw[i].phase;
    }
    GLuint vbo, iv1, iv2;
    glGenVertexArrays(1, &gGrassVAO);
    glGenBuffers(1, &vbo); glGenBuffers(1, &iv1); glGenBuffers(1, &iv2);
    glBindVertexArray(gGrassVAO);
    glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, sizeof(blades), blades, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3*sizeof(float), (void*)0);
    glBindBuffer(GL_ARRAY_BUFFER, iv1); glBufferData(GL_ARRAY_BUFFER, posS.size()*sizeof(float), posS.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0); glVertexAttribDivisor(1, 1);
    glBindBuffer(GL_ARRAY_BUFFER, iv2); glBufferData(GL_ARRAY_BUFFER, yawP.size()*sizeof(float), yawP.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 2*sizeof(float), (void*)0); glVertexAttribDivisor(2, 1);
    glBindVertexArray(0);
}

static void build_box() {
    const float v[] = {
        -0.5f,0, 0.5f, 0,0,1,  0.5f,0, 0.5f, 0,0,1,  0.5f,1, 0.5f, 0,0,1, -0.5f,1, 0.5f, 0,0,1,
         0.5f,0,-0.5f, 0,0,-1,-0.5f,0,-0.5f, 0,0,-1,-0.5f,1,-0.5f, 0,0,-1, 0.5f,1,-0.5f, 0,0,-1,
        -0.5f,0,-0.5f,-1,0,0, -0.5f,0, 0.5f,-1,0,0, -0.5f,1, 0.5f,-1,0,0, -0.5f,1,-0.5f,-1,0,0,
         0.5f,0, 0.5f, 1,0,0,  0.5f,0,-0.5f, 1,0,0,  0.5f,1,-0.5f, 1,0,0,  0.5f,1, 0.5f, 1,0,0,
        -0.5f,1, 0.5f, 0,1,0,  0.5f,1, 0.5f, 0,1,0,  0.5f,1,-0.5f, 0,1,0, -0.5f,1,-0.5f, 0,1,0,
    };
    const unsigned int idx[] = {0,1,2,0,2,3, 4,5,6,4,6,7, 8,9,10,8,10,11, 12,13,14,12,14,15, 16,17,18,16,18,19};
    GLuint vbo, ebo;
    glGenVertexArrays(1, &gBoxVAO);
    glGenBuffers(1, &vbo); glGenBuffers(1, &ebo);
    glBindVertexArray(gBoxVAO);
    glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo); glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)(3*sizeof(float)));
    glBindVertexArray(0);
}

static void draw_part(const Mat4& vp, float lx, float ly, float lz, float sx, float sy, float sz,
                      float r, float g, float b, float pitch=0.0f, float unlit=0.0f) {
    glUniformMatrix4fv(glGetUniformLocation(gCharProg, "uVP"), 1, GL_FALSE, vp.m);
    glUniform3f(glGetUniformLocation(gCharProg, "uPivot"), gPlayer.x, gPlayer.y, gPlayer.z);
    glUniform1f(glGetUniformLocation(gCharProg, "uYaw"), gPlayer.yaw);
    glUniform3f(glGetUniformLocation(gCharProg, "uLocalOffset"), lx, ly, lz);
    glUniform3f(glGetUniformLocation(gCharProg, "uScale"), sx, sy, sz);
    glUniform1f(glGetUniformLocation(gCharProg, "uPitch"), pitch);
    glUniform3f(glGetUniformLocation(gCharProg, "uColor"), r, g, b);
    glUniform3f(glGetUniformLocation(gCharProg, "uCamPos"), gCamX, gCamY, gCamZ);
    glUniform1f(glGetUniformLocation(gCharProg, "uUnlit"), unlit);
    glDrawElements(GL_TRIANGLES, 30, GL_UNSIGNED_INT, nullptr);
}

extern "C" {
JNIEXPORT void JNICALL Java_com_animeworld_game_MainActivity_nativeInit(JNIEnv*, jobject) {
    glEnable(GL_DEPTH_TEST);
    player_init(&gPlayer);
    gSkyProg = make_prog(SKY_VS, SKY_FS);
    gTerrainProg = make_prog(TERRAIN_VS, TERRAIN_FS);
    gGrassProg = make_prog(GRASS_VS, GRASS_FS);
    gCharProg = make_prog(CHAR_VS, CHAR_FS);
    glGenVertexArrays(1, &gSkyVAO);
    build_terrain();
    build_grass();
    build_box();
    LOGI("Anime OpenWorld ready with %d instanced grass tufts", gGrassCount);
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
    gCamY += ((gPlayer.y + 4.4f) - gCamY) * 0.11f;
    gCamZ += ((gPlayer.z + 7.2f) - gCamZ) * 0.11f;

    float aspect = (float)gWidth / (float)gHeight;
    float eye[3] = {gCamX, gCamY, gCamZ};
    float ctr[3] = {gPlayer.x, gPlayer.y + 0.75f, gPlayer.z};
    Mat4 vp = mat4_mul(mat4_perspective(0.84f, aspect, 0.2f, 140.0f), mat4_lookat(eye, ctr));

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // 1. Anime Sky Dome
    glDepthMask(GL_FALSE);
    glUseProgram(gSkyProg);
    glUniform1f(glGetUniformLocation(gSkyProg, "uTime"), gTime);
    glUniform1f(glGetUniformLocation(gSkyProg, "uAspect"), aspect);
    glBindVertexArray(gSkyVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDepthMask(GL_TRUE);

    // 2. Sculpted Valley Terrain
    glUseProgram(gTerrainProg);
    glUniformMatrix4fv(glGetUniformLocation(gTerrainProg, "uVP"), 1, GL_FALSE, vp.m);
    glUniform3f(glGetUniformLocation(gTerrainProg, "uCamPos"), gCamX, gCamY, gCamZ);
    glUniform1f(glGetUniformLocation(gTerrainProg, "uTime"), gTime);
    glBindVertexArray(gTerrainVAO);
    glDrawElements(GL_TRIANGLES, gTerrainIdxCount, GL_UNSIGNED_INT, nullptr);

    // 3. Swaying Grass Tufts (1 draw call!)
    glUseProgram(gGrassProg);
    glUniformMatrix4fv(glGetUniformLocation(gGrassProg, "uVP"), 1, GL_FALSE, vp.m);
    glUniform1f(glGetUniformLocation(gGrassProg, "uTime"), gTime);
    glUniform3f(glGetUniformLocation(gGrassProg, "uCamPos"), gCamX, gCamY, gCamZ);
    glBindVertexArray(gGrassVAO);
    glDrawArraysInstanced(GL_TRIANGLES, 0, gGrassVertCount, gGrassCount);

    // 4. Small Animated Anime Traveler
    float swing = sinf(gPlayer.walk_cycle) * 0.55f * gPlayer.move_amount;
    float bob = fabsf(sinf(gPlayer.walk_cycle)) * 0.065f * gPlayer.move_amount + sinf(gTime * 2.5f) * 0.012f;
    float scarfWave = -0.35f - gPlayer.move_amount * 0.65f + sinf(gTime * 5.2f) * 0.14f;

    glUseProgram(gCharProg);
    glBindVertexArray(gBoxVAO);
    // Soft ground shadow
    draw_part(vp, 0.0f, 0.02f, 0.0f, 0.58f, 0.015f, 0.58f, 0.14f, 0.25f, 0.22f, 0.0f, 1.0f);
    // Legs
    draw_part(vp,-0.09f, 0.02f+bob*0.3f, 0.0f, 0.11f, 0.24f, 0.12f, 0.16f, 0.18f, 0.26f, swing);
    draw_part(vp, 0.09f, 0.02f+bob*0.3f, 0.0f, 0.11f, 0.24f, 0.12f, 0.16f, 0.18f, 0.26f,-swing);
    // Indigo haori tunic
    draw_part(vp, 0.0f, 0.22f+bob, 0.0f, 0.34f, 0.36f, 0.22f, 0.13f, 0.24f, 0.44f);
    // Arms
    draw_part(vp,-0.22f, 0.26f+bob, 0.0f, 0.10f, 0.28f, 0.10f, 0.18f, 0.32f, 0.54f,-swing*0.7f);
    draw_part(vp, 0.22f, 0.26f+bob, 0.0f, 0.10f, 0.28f, 0.10f, 0.18f, 0.32f, 0.54f, swing*0.7f);
    // Cream collar & flowing crimson scarf
    draw_part(vp, 0.0f, 0.54f+bob, 0.0f, 0.37f, 0.08f, 0.25f, 0.90f, 0.20f, 0.24f);
    draw_part(vp, 0.0f, 0.48f+bob,-0.16f, 0.16f, 0.06f, 0.34f, 0.92f, 0.24f, 0.28f, scarfWave);
    // Head & anime hair silhouette
    draw_part(vp, 0.0f, 0.62f+bob, 0.0f, 0.28f, 0.27f, 0.28f, 0.98f, 0.86f, 0.74f);
    draw_part(vp, 0.0f, 0.82f+bob,-0.02f, 0.32f, 0.13f, 0.32f, 0.16f, 0.14f, 0.24f);
    draw_part(vp, 0.0f, 0.72f+bob,-0.14f, 0.28f, 0.14f, 0.08f, 0.16f, 0.14f, 0.24f);
    glBindVertexArray(0);
}
}
