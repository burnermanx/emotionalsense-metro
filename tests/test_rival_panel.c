#undef NDEBUG
#include "../game/edition.h"
#include "../game/rival_panel.h"

#include <assert.h>
#include <math.h>

int main(void) {
#ifdef METRO_FN_GUM_DRAW
    const float up = METRO_RIVAL_UP, down = METRO_RIVAL_DOWN;
    /* header up, footer down, the blank strip between them stretched */
    assert(metro_rival_tall_y(83.f) == 83.f - up);
    assert(metro_rival_tall_y(194.5f) == 194.5f - up);
    assert(fabsf(metro_rival_tall_y(196.5f) - (200.f + down)) < 0.01f);
    assert(metro_rival_tall_y(200.f) == 200.f + down);
    assert(metro_rival_tall_y(225.f) == 225.f + down);
    /* the panel's art (from 75 on the CE and 77 on the BS, down to 229) stays on the screen */
    assert(metro_rival_tall_y(75.f) >= 0.f && metro_rival_tall_y(229.f) <= 273.f);
    for (int i = 0; i < 272 * 100; i++) {       /* never goes back and never jumps (the strip's slope is under 60) */
        const float d = metro_rival_tall_y((float)(i + 1) / 100.f) - metro_rival_tall_y((float)i / 100.f);
        assert(d >= -0.001f && d < 0.6f);
    }
    assert(METRO_RIVAL_FRAME_L == 0u || metro_rival_pair_dx(1, METRO_RIVAL_FRAME_L) == METRO_RIVAL_DX_PHOTO);
    assert(METRO_RIVAL_FRAME_R == 0u || metro_rival_pair_dx(1, METRO_RIVAL_FRAME_R) == METRO_RIVAL_DX_PHOTO);
    assert(METRO_RIVAL_STRIP_R == 0u || metro_rival_pair_dx(1, METRO_RIVAL_STRIP_R) == 377.f);
    assert(metro_rival_pair_dx(1, 23) == METRO_RIVAL_DX_PHOTO);
    assert(metro_rival_pair_dx(1, 30) == METRO_RIVAL_DX_LEVEL);
    assert(metro_rival_pair_dx(1, 25) == METRO_RIVAL_DX_LABEL);
    assert(metro_rival_pair_dx(1, 5) == 0.f);
    assert(metro_rival_pair_dx(1, 18) == 0.f);     /* the art stays */
    assert(metro_rival_pair_dx(2, 5) == 344.f);
#endif
    return 0;
}
