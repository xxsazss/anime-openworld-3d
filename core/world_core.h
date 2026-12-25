#ifndef WORLD_CORE_H
#define WORLD_CORE_H

#ifdef __cplusplus
extern "C" {
#endif

#define WORLD_HALF_SIZE 56.0f
#define MAX_GRASS_TUFTS 650

typedef struct {
    float x;
    float y;
    float z;
    float scale;
    float yaw;
    float phase;
} GrassTuft;

typedef struct {
    float x;
    float y;
    float z;
    float yaw;
    float walk_cycle;
    float move_amount;
    float speed;
} PlayerState;

float world_height(float x, float z);
float world_path_mask(float x, float z);
int world_generate_grass(GrassTuft* out, int max_count);
void player_init(PlayerState* p);
void player_update(PlayerState* p, float input_x, float input_z, float dt);

#ifdef __cplusplus
}
#endif
#endif
