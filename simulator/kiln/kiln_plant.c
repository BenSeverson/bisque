#include "kiln_plant.h"

#define AMBIENT_C         20.0f
#define ELEMENT_W         5000.0f
#define CHAMBER_J_PER_K   2000.0f
#define LOAD_J_PER_K      30000.0f
#define CHAMBER_TO_LOAD_W 30.0f   /* per K */
#define WALL_LOSS_W       1.6f    /* per K above ambient */
#define RADIANT_AREA_M2   0.0033f /* effective, emissivity folded in */
#define STEFAN_BOLTZMANN  5.67e-8f
#define PROBE_LAG_S       8.0f

static float pow4(float x)
{
    return x * x * x * x;
}

void kiln_plant_init(kiln_plant_t *p, float temp_c)
{
    p->chamber_c = temp_c;
    p->load_c = temp_c;
    p->probe_c = temp_c;
}

void kiln_plant_step(kiln_plant_t *p, bool element_on, float dt_s)
{
    float to_load = CHAMBER_TO_LOAD_W * (p->chamber_c - p->load_c);
    float lost = WALL_LOSS_W * (p->load_c - AMBIENT_C) +
                 STEFAN_BOLTZMANN * RADIANT_AREA_M2 * (pow4(p->load_c + 273.15f) - pow4(AMBIENT_C + 273.15f));

    p->chamber_c += ((element_on ? ELEMENT_W : 0.0f) - to_load) / CHAMBER_J_PER_K * dt_s;
    p->load_c += (to_load - lost) / LOAD_J_PER_K * dt_s;
    p->probe_c += (p->chamber_c - p->probe_c) * dt_s / PROBE_LAG_S;
}
