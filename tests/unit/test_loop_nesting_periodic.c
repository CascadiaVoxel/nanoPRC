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

/* Finding the outer loop of a face by how its loops nest in uv, in two cases that used to fail
   with "Could not determine outer loop":

   1. A face with a loop whose samples are all one point (a degenerate vertex loop) beside its
      real outline. The point lies in no polygon and its own polygon holds nothing, so no loop
      "contained all the others". A point loop is now left out of the test.

   2. A face on a surface that closes on itself (a cone, a cylinder, a torus, a closed NURBS),
      whose loops are mapped to uv one at a time: a hole can come out a whole period away from
      the outline round it (u = -1.3 for a hole in a sector that runs from 1.57 to 2 pi).
      prc_shift_loops_into_largest moves it back by whole periods, and only when that puts it
      inside; a loop that is inside already, or that no whole period brings inside, is not moved. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

#define SIDES 32
#define TWO_PI 6.283185307179586

static void
make_circle(prc_loop_samples *loop, double cx, double cy, double r)
{
    uint32_t i;

    memset(loop, 0, sizeof *loop);
    loop->num_samples = SIDES + 1;
    loop->uv_samples = (prc_vec2 *)calloc(SIDES + 1, sizeof(prc_vec2));
    for (i = 0; i < SIDES; i++)
    {
        double a = TWO_PI * (double)i / (double)SIDES;

        loop->uv_samples[i].x = cx + r * cos(a);
        loop->uv_samples[i].y = cy + r * sin(a);
    }
    loop->uv_samples[SIDES] = loop->uv_samples[0];
}

/* A loop of two samples at one point */
static void
make_point(prc_loop_samples *loop, double x, double y)
{
    memset(loop, 0, sizeof *loop);
    loop->num_samples = 2;
    loop->uv_samples = (prc_vec2 *)calloc(2, sizeof(prc_vec2));
    loop->uv_samples[0].x = loop->uv_samples[1].x = x;
    loop->uv_samples[0].y = loop->uv_samples[1].y = y;
}

int
main(void)
{
    prc_context *ctx;
    prc_loop_samples loops[3];
    uint32_t i;

    PRC_TEST_BEGIN("loop_nesting_periodic");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT(ctx != NULL);

    /* 1. A point loop outside the outline, listed first: the outline is the outer loop */
    make_point(&loops[0], 0.0, 5.0);
    make_circle(&loops[1], 0.0, -2.0, 1.0);
    PRC_ASSERT_EQ(prc_assign_outer_loop_by_nesting(ctx, 2, loops, 0), 0);
    PRC_ASSERT_EQ(loops[0].is_outer_loop, 0);
    PRC_ASSERT_EQ(loops[1].is_outer_loop, 1);
    free(loops[0].uv_samples);
    free(loops[1].uv_samples);

    /* ... and a point loop inside the outline does not stop the outline being found either */
    make_circle(&loops[0], 0.0, 0.0, 3.0);
    make_point(&loops[1], 0.5, 0.5);
    PRC_ASSERT_EQ(prc_assign_outer_loop_by_nesting(ctx, 2, loops, 0), 0);
    PRC_ASSERT_EQ(loops[0].is_outer_loop, 1);
    free(loops[0].uv_samples);
    free(loops[1].uv_samples);

    /* 2. A hole a whole period of u to the left of its outline: without the shift no loop
       contains the other, with it the hole is back inside and the outline is found */
    make_circle(&loops[0], 3.0, 1.0, 1.0);
    make_circle(&loops[1], 3.0 - TWO_PI, 1.0, 0.2);
    PRC_ASSERT(prc_assign_outer_loop_by_nesting(ctx, 2, loops, 0) != 0);
    loops[0].is_outer_loop = loops[1].is_outer_loop = 0;
    prc_shift_loops_into_largest(2, loops, TWO_PI, 0.0);
    PRC_ASSERT(fabs(loops[1].uv_samples[0].x - (3.0 + 0.2)) < 1e-9);
    PRC_ASSERT(fabs(loops[1].uv_samples[SIDES].x - (3.0 + 0.2)) < 1e-9);
    PRC_ASSERT(fabs(loops[1].uv_samples[0].y - 1.0) < 1e-9);
    PRC_ASSERT_EQ(prc_assign_outer_loop_by_nesting(ctx, 2, loops, 0), 0);
    PRC_ASSERT_EQ(loops[0].is_outer_loop, 1);
    PRC_ASSERT_EQ(loops[1].is_outer_loop, 0);
    free(loops[0].uv_samples);
    free(loops[1].uv_samples);

    /* A period of 0 means the axis does not close: nothing moves */
    make_circle(&loops[0], 3.0, 1.0, 1.0);
    make_circle(&loops[1], 3.0 - TWO_PI, 1.0, 0.2);
    prc_shift_loops_into_largest(2, loops, 0.0, 0.0);
    PRC_ASSERT(fabs(loops[1].uv_samples[0].x - (3.0 - TWO_PI + 0.2)) < 1e-9);
    free(loops[0].uv_samples);
    free(loops[1].uv_samples);

    /* A hole that is inside already is not moved, and one that no whole period brings inside
       (the far side of the sector) is left where it is */
    make_circle(&loops[0], 3.0, 1.0, 1.0);
    make_circle(&loops[1], 3.0, 1.0, 0.2);
    make_circle(&loops[2], 3.0 - 3.0, 1.0, 0.2);
    prc_shift_loops_into_largest(3, loops, TWO_PI, 0.0);
    PRC_ASSERT(fabs(loops[1].uv_samples[0].x - 3.2) < 1e-9);
    PRC_ASSERT(fabs(loops[2].uv_samples[0].x - 0.2) < 1e-9);
    for (i = 0; i < 3; i++)
        free(loops[i].uv_samples);

    /* The same along v, for a surface that closes in v */
    make_circle(&loops[0], 1.0, 3.0, 1.0);
    make_circle(&loops[1], 1.0, 3.0 + TWO_PI, 0.2);
    prc_shift_loops_into_largest(2, loops, 0.0, TWO_PI);
    PRC_ASSERT(fabs(loops[1].uv_samples[0].y - 3.0) < 1e-9);
    PRC_ASSERT_EQ(prc_assign_outer_loop_by_nesting(ctx, 2, loops, 0), 0);
    free(loops[0].uv_samples);
    free(loops[1].uv_samples);

    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    PRC_TEST_END;
}
