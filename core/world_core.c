#include "world_core.h"
#include <math.h>

static unsigned int lcg_next(unsigned int* s) {
    *s = (*s * 1664525u + 1013904223u);
    return *s;
}

static float lcg_f01(unsigned int* s) {
    return (float)(lcg_next(s) & 0x00FFFFFFu) / (float)0x01000000u;
}

static float smoothstep_f(float e0, float e1, float x) {
    float t = (x - e0) / (e1 - e0);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

float world_height(float x, float z) {
    /* Rolling valley floor */
    float h = 0.0f;
    h += sinf(x * 0.068f) * cosf(z * 0.062f) * 1.65f;
    h += sinf((x + z) * 0.125f) * 0.52f;
    h += cosf((x * 0.17f) - (z * 0.15f)) * 0.28f;

    /* Gentle flat meadow around spawn */
    float r2 = x * x + z * z;
    float center_flat = 1.0f - expf(-r2 / 55.0f);
    h *= center_flat;

    /* Distant framing hills around world perimeter for open-world depth */
    float r = sqrtf(r2);
    float rim = smoothstep_f(28.0f, 54.0f, r);
    float ridge = 0.55f + 0.45f * sinf(atan2f(z, x) * 5.0f + 0.8f);
    h += rim * rim * (5.2f * ridge + 1.8f);

    return h;
}

float world_path_mask(float x, float z) {
    float curve = sinf(z * 0.082f) * 4.6f + cosf(z * 0.036f) * 2.2f;
    float wobble = sinf(x * 0.35f + z * 0.27f) * 0.38f;
    float dist = fabsf(x - curve) + wobble;
    return 1.0f - smoothstep_f(1.25f, 2.65f, dist);
}

int world_generate_grass(GrassTuft* out, int max_count) {
    if (!out || max_count <= 0) return 0;
    int target = (max_count > MAX_GRASS_TUFTS) ? MAX_GRASS_TUFTS : max_count;
    unsigned int seed = 20261225u;
    int written = 0;

    for (int i = 0; i < target * 4 && written < target; ++i) {
        float x = (lcg_f01(&seed) * 2.0f - 1.0f) * 34.0f;
        float z = (lcg_f01(&seed) * 2.0f - 1.0f) * 34.0f;
        if (world_path_mask(x, z) > 0.22f) continue;

        GrassTuft g;
        g.x = x;
        g.z = z;
        g.y = world_height(x, z);
        g.scale = 0.26f + lcg_f01(&seed) * 0.28f;
        g.yaw = lcg_f01(&seed) * 6.2831853f;
        g.phase = lcg_f01(&seed) * 6.2831853f;
        out[written++] = g;
    }
    return written;
}

static float wrap_angle(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

void player_init(PlayerState* p) {
    if (!p) return;
    p->x = 0.0f;
    p->z = 2.0f;
    p->y = world_height(p->x, p->z);
    p->yaw = 3.14159265f;
    p->walk_cycle = 0.0f;
    p->move_amount = 0.0f;
    p->speed = 6.0f;
}

void player_update(PlayerState* p, float input_x, float input_z, float dt) {
    if (!p || dt <= 0.0f) return;
    if (dt > 0.05f) dt = 0.05f;

    float len = sqrtf(input_x * input_x + input_z * input_z);
    if (len > 0.05f) {
        if (len > 1.0f) {
            input_x /= len;
            input_z /= len;
            len = 1.0f;
        }
        p->x += input_x * p->speed * dt;
        p->z += input_z * p->speed * dt;
        float target_yaw = atan2f(input_x, input_z);
        p->yaw = wrap_angle(p->yaw + wrap_angle(target_yaw - p->yaw) * 0.18f);
        p->walk_cycle += len * dt * 11.5f;
        p->move_amount += (len - p->move_amount) * 0.22f;
    } else {
        p->move_amount += (0.0f - p->move_amount) * 0.16f;
    }

    float limit = WORLD_HALF_SIZE - 8.0f;
    if (p->x > limit) p->x = limit;
    if (p->x < -limit) p->x = -limit;
    if (p->z > limit) p->z = limit;
    if (p->z < -limit) p->z = -limit;
    p->y = world_height(p->x, p->z);
}
