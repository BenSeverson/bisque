#pragma once

#include <stdbool.h>

/* Thermal model of a small electric kiln.
 *
 * Two heat stores: the chamber (elements and air, light, what the thermocouple
 * sees) and the load (ware and brick, heavy). The elements heat the chamber,
 * the chamber heats the load, and the load loses heat through the walls by
 * conduction and radiation. The constants are chosen to behave like a 5 kW
 * front-loader, not measured on one: about 600 °C/hr from cold at full power,
 * roughly 60% duty to hold 1300 °C, and a cool-down that slows as it goes. */

typedef struct {
    float chamber_c;
    float load_c;
    float probe_c; /* thermocouple tip, lagging the chamber */
} kiln_plant_t;

void kiln_plant_init(kiln_plant_t *p, float temp_c);
void kiln_plant_step(kiln_plant_t *p, bool element_on, float dt_s);
