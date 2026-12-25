#include "../core/world_core.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main(void) {
    float h0 = world_height(0.0f, 0.0f);
    float h_edge = world_height(48.0f, 0.0f);
    assert(isfinite(h0) && isfinite(h_edge));
    assert(fabsf(h0) < 0.01f);
    assert(h_edge > 2.0f);

    GrassTuft grass[MAX_GRASS_TUFTS];
    int count = world_generate_grass(grass, MAX_GRASS_TUFTS);
    assert(count == MAX_GRASS_TUFTS);
    for (int i = 0; i < count; ++i) {
        assert(isfinite(grass[i].x) && isfinite(grass[i].y) && isfinite(grass[i].z));
        assert(world_path_mask(grass[i].x, grass[i].z) <= 0.221f);
    }

    PlayerState p;
    player_init(&p);
    player_update(&p, 1.0f, 0.0f, 0.05f);
    assert(p.x > 0.2f);
    assert(p.move_amount > 0.1f);
    assert(isfinite(p.y));

    for (int i = 0; i < 400; ++i) {
        player_update(&p, 1.0f, -1.0f, 0.05f);
    }
    assert(p.x <= WORLD_HALF_SIZE - 8.0f + 0.001f);
    assert(p.z >= -(WORLD_HALF_SIZE - 8.0f) - 0.001f);

    printf("ANIME_WORLD_TESTS_PASSED: grass=%d h0=%.3f h_edge=%.2f end=(%.2f,%.2f)\n",
           count, h0, h_edge, p.x, p.z);
    return 0;
}
