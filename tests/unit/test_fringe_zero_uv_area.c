/* Copyright (C) 2023-2026 CascadiaVoxel LLC

    nanoPRC is free software: you can redistribute it and/or modify it under
    the terms of the GNU Affero General Public License as published by the
    Free Software Foundation, either version 3 of the License, or (at your
    option) any later version.

    nanoPRC is distributed in the hope that it will be useful, but WITHOUT
    ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
    FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public
    License for more details.

    You should have received a copy of the GNU Affero General Public License
    along with nanoPRC. If not, see <https://www.gnu.org/licenses/>.
*/

/* The fringe between a trimmed face's kept grid cells and its trim loops can hold triangles with
   no area in uv: three samples along a straight stretch of a loop. On a cone or cylinder that
   stretch is an arc of the rim, so the triangle lies flat in the plane of the rim, across the end
   face. prc_drop_zero_uv_area_triangles drops those and keeps the rest in their order. The test
   is relative to the triangle's own size, so a small triangle that does have area is kept. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

int main(void)
{
    /* 0..2: three samples along v = 0.3 (a straight stretch of a loop)
       3: off that line, so 0-1-3 has area
       4..6: a triangle 1e-6 across, with area
       7..9: a long thin triangle, height 1e-3 of its length: kept
       10..12: the same with height 1e-12 of its length: dropped */
    prc_vec2 uv[13];
    uint32_t tris[] = {
        0, 1, 3,    /* kept */
        0, 1, 2,    /* collinear: dropped */
        4, 5, 6,    /* small, kept */
        1, 1, 3,    /* a repeated corner: dropped */
        7, 8, 9,    /* thin, kept */
        10, 11, 12, /* far thinner: dropped */
        2, 1, 0     /* collinear, the other way round: dropped */
    };
    uint32_t n = sizeof tris / sizeof tris[0] / 3;
    uint32_t kept;

    PRC_TEST_BEGIN("fringe_zero_uv_area");

    uv[0].x = 0.1; uv[0].y = 0.3;
    uv[1].x = 0.45; uv[1].y = 0.3;
    uv[2].x = 0.9; uv[2].y = 0.3;
    uv[3].x = 0.2; uv[3].y = 0.7;
    uv[4].x = 0.5; uv[4].y = 0.5;
    uv[5].x = 0.5 + 1e-6; uv[5].y = 0.5;
    uv[6].x = 0.5 + 0.3e-6; uv[6].y = 0.5 + 0.8e-6;
    uv[7].x = 0.0; uv[7].y = 0.0;
    uv[8].x = 2.0; uv[8].y = 0.0;
    uv[9].x = 0.7; uv[9].y = 2e-3;
    uv[10].x = 0.0; uv[10].y = 0.0;
    uv[11].x = 2.0; uv[11].y = 0.0;
    uv[12].x = 0.7; uv[12].y = 2e-12;

    kept = prc_drop_zero_uv_area_triangles(uv, tris, n);
    PRC_ASSERT_EQ(kept, 3);
    PRC_ASSERT_EQ(tris[0], 0); PRC_ASSERT_EQ(tris[1], 1); PRC_ASSERT_EQ(tris[2], 3);
    PRC_ASSERT_EQ(tris[3], 4); PRC_ASSERT_EQ(tris[4], 5); PRC_ASSERT_EQ(tris[5], 6);
    PRC_ASSERT_EQ(tris[6], 7); PRC_ASSERT_EQ(tris[7], 8); PRC_ASSERT_EQ(tris[8], 9);

    /* nothing to drop: all kept, unchanged */
    {
        uint32_t good[] = { 0, 1, 3, 4, 5, 6 };
        PRC_ASSERT_EQ(prc_drop_zero_uv_area_triangles(uv, good, 2), 2);
        PRC_ASSERT_EQ(good[3], 4); PRC_ASSERT_EQ(good[5], 6);
    }

    /* no triangles */
    PRC_ASSERT_EQ(prc_drop_zero_uv_area_triangles(uv, tris, 0), 0);

    PRC_TEST_END;
}
