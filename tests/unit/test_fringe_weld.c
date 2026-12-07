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

/* A cut along a trim curve that passes next to a corner of a grid cell leaves a point almost on the
   corner, and with it a sliver triangle or one with no area. prc_weld_fringe_vertices puts such points on
   the same uv, taking the point on the cell lattice (the corners and midpoints neighbouring cells share
   exactly) as the one that stays, so the edge it shares with a grid cell does not move. Points that are
   apart stay where they are. */

#include <stdint.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

/* Lattice of step 1/8 from the origin, tolerance 1/1000 of a step */
#define STEP 0.125
#define TOL (STEP / 1000.0)

static prc_vec2
pt(double x, double y)
{
    prc_vec2 p;

    p.x = x;
    p.y = y;
    return p;
}

int
main(void)
{
    prc_context *ctx;
    prc_vec2 v[8];
    uint32_t moved;

    PRC_TEST_BEGIN("fringe_weld");
    ctx = prc_api_new_context(NULL);
    PRC_ASSERT(ctx != NULL);

    /* A cut point 1e-5 from a lattice corner: it goes to the corner, not the corner to it */
    v[0] = pt(0.125 + 1e-5, 0.25 - 1e-5); /* the cut point, first in the array */
    v[1] = pt(0.125, 0.25);               /* the corner */
    moved = prc_weld_fringe_vertices(ctx, v, 2, pt(0.0, 0.0), STEP, STEP, TOL, TOL);
    PRC_ASSERT_EQ((int)moved, 1);
    PRC_ASSERT(v[0].x == 0.125 && v[0].y == 0.25);
    PRC_ASSERT(v[1].x == 0.125 && v[1].y == 0.25);

    /* Two points off the lattice, close together: they meet at the first */
    v[0] = pt(0.3, 0.7);
    v[1] = pt(0.3 + 1e-6, 0.7 + 1e-6);
    moved = prc_weld_fringe_vertices(ctx, v, 2, pt(0.0, 0.0), STEP, STEP, TOL, TOL);
    PRC_ASSERT_EQ((int)moved, 1);
    PRC_ASSERT(v[1].x == v[0].x && v[1].y == v[0].y);
    PRC_ASSERT(v[0].x == 0.3 && v[0].y == 0.7);

    /* Points farther apart than the tolerance are left alone */
    v[0] = pt(0.3, 0.7);
    v[1] = pt(0.3 + 10.0 * TOL, 0.7);
    moved = prc_weld_fringe_vertices(ctx, v, 2, pt(0.0, 0.0), STEP, STEP, TOL, TOL);
    PRC_ASSERT_EQ((int)moved, 0);
    PRC_ASSERT(v[1].x == 0.3 + 10.0 * TOL);

    /* A pair that straddles a boundary of the tolerance grid is caught by the second pass */
    v[0] = pt(5.0 * TOL - 1e-9, 0.7); /* just below the boundary at 5 * TOL */
    v[1] = pt(5.0 * TOL + 1e-9, 0.7); /* just above it */
    moved = prc_weld_fringe_vertices(ctx, v, 2, pt(0.0, 0.0), STEP, STEP, TOL, TOL);
    PRC_ASSERT_EQ((int)moved, 1);
    PRC_ASSERT(v[0].x == v[1].x && v[0].y == v[1].y);

    /* The lattice has an origin that is not 0: the corner is at origin + 1 and 2 steps, and a lattice that
       started at 0 would not see it as a corner */
    v[0] = pt(0.05 + STEP + 2e-5, 0.07 + 2.0 * STEP);
    v[1] = pt(0.05 + STEP, 0.07 + 2.0 * STEP);
    moved = prc_weld_fringe_vertices(ctx, v, 2, pt(0.05, 0.07), STEP, STEP, TOL, TOL);
    PRC_ASSERT_EQ((int)moved, 1);
    PRC_ASSERT(v[0].x == 0.05 + STEP && v[0].y == 0.07 + 2.0 * STEP);

    /* A single point, or none, and a zero tolerance, change nothing */
    v[0] = pt(0.3, 0.7);
    PRC_ASSERT_EQ((int)prc_weld_fringe_vertices(ctx, v, 1, pt(0.0, 0.0), STEP, STEP, TOL, TOL), 0);
    PRC_ASSERT_EQ((int)prc_weld_fringe_vertices(ctx, v, 0, pt(0.0, 0.0), STEP, STEP, TOL, TOL), 0);
    v[1] = pt(0.3, 0.7);
    PRC_ASSERT_EQ((int)prc_weld_fringe_vertices(ctx, v, 2, pt(0.0, 0.0), STEP, STEP, 0.0, 0.0), 0);

    PRC_TEST_END;
}
