#undef NDEBUG
#include "../game/edition.h"
#include "../game/rival_lane.h"

#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    float x0, x1, y0, y1;
    uint32_t lane;
    for (uint32_t p = 0; p < 6; p++) {       /* every pattern: inside the box, and the columns do not overlap */
        float used[16][2];
        int n = 0;
        for (uint32_t code = 0; code < 256; code++) {
            const int kind = metro_rival_lane_column(p, code, &x0, &x1, &lane);
            if (!kind) continue;
            assert(x0 > METRO_RLANE_X0 && x1 < METRO_RLANE_X1 && x1 - x0 > 8.f && lane < 11u);
            if (kind != METRO_RLANE_NOTE) continue;
            for (int i = 0; i < n; i++) assert(x1 <= used[i][0] || x0 >= used[i][1]);
            used[n][0] = x0; used[n++][1] = x1;
        }
        assert(n == (p == 0 ? 2 : p == 2 ? 5 : p == 3 || p == 5 ? 6 : 4));
        assert((metro_rival_lane_column(p, 11, &x0, &x1, &lane) == METRO_RLANE_SIDE) == (p >= 4));
    }
    assert(!metro_rival_lane_column(1, 12, &x0, &x1, &lane) && !metro_rival_lane_column(0, 4, &x0, &x1, &lane));
    assert(!metro_rival_lane_column(6, 3, &x0, &x1, &lane) && !metro_rival_lane_column(1, 2, &x0, &x1, &lane));

    static const char *const colours[6] = { "...", "wbbw", "wbwbw", "wbwwbw", "wbbw", "wbwwbw" };
    for (uint32_t p = 0; p < 6; p++)        /* code 3 is the leftmost column */
        for (uint32_t i = 0; i < 6; i++) assert(metro_rival_lane_blue(p, 3 + i) == (i < strlen(colours[p]) && colours[p][i] == 'b'));
    assert(!metro_rival_lane_blue(1, 13) && !metro_rival_lane_blue(6, 4) && !metro_rival_lane_blue(1, 2));

    const float px = 0.5f;
    assert(metro_rival_lane_span(0, 0, px, &y0, &y1) && y1 == METRO_RLANE_LINE && y0 == METRO_RLANE_LINE - 3.f);
    assert(!metro_rival_lane_span(-1, 0, px, &y0, &y1));                        /* passed */
    assert(!metro_rival_lane_span(10000, 0, px, &y0, &y1));                     /* far */
    assert(metro_rival_lane_span(-50, 100, px, &y0, &y1) && y1 == METRO_RLANE_LINE && y0 < y1 - 3.f);   /* held, cut at the line */
    assert(metro_rival_lane_span(0, 100000, px, &y0, &y1) && y0 == METRO_RLANE_TOP);                    /* and at the top */
    assert(!metro_rival_lane_span(-200, 100, px, &y0, &y1));
    srand(1);
    for (int i = 0; i < 200000; i++) {
        const int32_t dt = rand() % 40000 - 20000;
        const uint32_t len = (uint32_t)(rand() % 65536);
        if (metro_rival_lane_span(dt, len, (float)(rand() % 10000) / 1000.f + 0.001f, &y0, &y1))
            assert(y0 >= METRO_RLANE_TOP && y1 <= METRO_RLANE_LINE && y0 <= y1);
    }
    return 0;
}
