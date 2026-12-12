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

/* prc_planar_loops_cross: whether the boundary of a planar face, as its loops in uv, crosses itself or
   another loop. It is what lets the exact-geometry tessellation tell a face with a self-crossing outline
   (smallBMS of prc-db has one: a near-complete circle whose end crosses the arc that follows) from a face
   that failed for another reason: only the first is left out, as a face with nothing to draw. */

#include <stdlib.h>
#include <string.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

/* A closed loop from n points given as x, y pairs; the first point is repeated at the end */
static void
make_loop(prc_loop_samples *loop, const double *xy, uint32_t n)
{
    uint32_t i;

    memset(loop, 0, sizeof *loop);
    loop->num_samples = n + 1;
    loop->uv_samples = (prc_vec2 *)calloc(n + 1, sizeof(prc_vec2));
    for (i = 0; i < n; i++)
    {
        loop->uv_samples[i].x = xy[2 * i];
        loop->uv_samples[i].y = xy[2 * i + 1];
    }
    loop->uv_samples[n] = loop->uv_samples[0];
    loop->is_outer_loop = 1;
}

int
main(void)
{
    static const double square[8] = { 0, 0, 4, 0, 4, 4, 0, 4 };
    static const double hole[8] = { 1, 1, 1, 3, 3, 3, 3, 1 };
    static const double bowtie[8] = { 0, 0, 4, 4, 4, 0, 0, 4 };      /* the two diagonals cross at (2, 2) */
    static const double overlap[8] = { 2, 2, 6, 2, 6, 6, 2, 6 };     /* a second square over a corner of the first */
    static const double apart[8] = { 10, 10, 11, 10, 11, 11, 10, 11 };
    /* touches itself at a vertex, crosses nowhere: two triangles sharing the point (2, 2) */
    static const double pinch[12] = { 0, 0, 2, 2, 4, 0, 4, 4, 2, 2, 0, 4 };
    prc_loop_samples loops[2];

    PRC_TEST_BEGIN("test_planar_loops_cross");

    /* a square does not cross itself */
    make_loop(&loops[0], square, 4);
    PRC_ASSERT_EQ(prc_planar_loops_cross(1, loops), 0);

    /* a bowtie does */
    make_loop(&loops[0], bowtie, 4);
    PRC_ASSERT_EQ(prc_planar_loops_cross(1, loops), 1);

    /* a hole inside a square: no crossing */
    make_loop(&loops[0], square, 4);
    make_loop(&loops[1], hole, 4);
    loops[1].is_outer_loop = 0;
    PRC_ASSERT_EQ(prc_planar_loops_cross(2, loops), 0);

    /* two loops that overlap cross each other */
    make_loop(&loops[0], square, 4);
    make_loop(&loops[1], overlap, 4);
    PRC_ASSERT_EQ(prc_planar_loops_cross(2, loops), 1);

    /* two loops far apart do not */
    make_loop(&loops[0], square, 4);
    make_loop(&loops[1], apart, 4);
    PRC_ASSERT_EQ(prc_planar_loops_cross(2, loops), 0);

    /* touching at a vertex is not crossing */
    make_loop(&loops[0], pinch, 6);
    PRC_ASSERT_EQ(prc_planar_loops_cross(1, loops), 0);

    /* a loop with no uv samples, and no loops, are ignored */
    memset(&loops[0], 0, sizeof loops[0]);
    PRC_ASSERT_EQ(prc_planar_loops_cross(1, loops), 0);
    PRC_ASSERT_EQ(prc_planar_loops_cross(0, loops), 0);

    PRC_TEST_END;
}
