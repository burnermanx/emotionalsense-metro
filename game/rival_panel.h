#ifndef METRO_RIVAL_PANEL_H
#define METRO_RIVAL_PANEL_H
#include <stdint.h>
float metro_rival_tall_y(float y);                  /* where a height of the rival's panel art goes when it is drawn tall */
float metro_rival_pair_dx(int scene, uint32_t part);    /* how far a value of one player sits from the same value of the other; 0: the panel's own art */
#endif
