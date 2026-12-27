#undef NDEBUG
#include "../game/rival_panel.h"

#include <assert.h>
#include <math.h>

int main(void) {
    /* header up 64, footer down 44, the blank strip between them stretched */
    assert(metro_rival_tall_y(83.f) == 19.f);
    assert(metro_rival_tall_y(194.5f) == 130.5f);
    assert(fabsf(metro_rival_tall_y(196.5f) - 244.f) < 0.01f);
    assert(metro_rival_tall_y(200.f) == 244.f);
    assert(metro_rival_tall_y(225.f) == 269.f);
    for (int i = 0; i < 272 * 100; i++) {       /* never goes back and never jumps (the strip's slope is under 60) */
        const float d = metro_rival_tall_y((float)(i + 1) / 100.f) - metro_rival_tall_y((float)i / 100.f);
        assert(d >= -0.001f && d < 0.6f);
    }
    assert(metro_rival_pair_dx(1, 8) == 426.f);
    assert(metro_rival_pair_dx(1, 19) == 426.f);
    assert(metro_rival_pair_dx(1, 21) == 377.f);
    assert(metro_rival_pair_dx(1, 23) == 426.f);
    assert(metro_rival_pair_dx(1, 25) == 344.f);
    assert(metro_rival_pair_dx(1, 5) == 0.f);
    assert(metro_rival_pair_dx(2, 5) == 344.f);
    return 0;
}
