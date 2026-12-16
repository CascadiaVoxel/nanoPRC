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

/* prc_subdivide_trim_boundary_triangle_ex with exact_clip set: a piece of the uv triangle that one chain
   of consecutive loop segments crosses is cut out exactly, even at depth 0, where without it a piece
   whose three corners are on one side of the trim is kept whole or dropped whole.

   The triangle is (0,0) (1,0) (0,1), anticlockwise.

   1. A loop corner inside the triangle with all three triangle corners outside the region (a convex
      corner of the region poking through the triangle's long edge): the part inside is a small triangle
      of area ~0.1467. Without the clip the piece is dropped and the area is 0 (a hole).
   2. All three corners inside the region and a thin notch of the outside whose tip is inside the triangle:
      the area is 0.5 - 0.01 = 0.49. Without the clip the piece is kept whole, 0.5 (an overshoot).
   3. Two separate chains cross it (a strip): not a case for the clip. It falls back to splitting, and the
      area comes out within a few percent of 0.14.

   In every case the pieces are anticlockwise like the triangle, and none overlap (their areas add up to the
   area of the region inside the triangle, not more). */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_context.h"
#include "prc_tessellation_exact_geom.h"

#define MAX_LOOP 16

static prc_vec2
pt(double x, double y)
{
    prc_vec2 p;

    p.x = x;
    p.y = y;
    return p;
}

/* Fills the triangle's part inside the loop, returns the total area of the pieces; *all_ccw says whether every
   piece is anticlockwise */
static double
fill_area(prc_context *ctx, const prc_vec2 *loop_pts, uint32_t n, uint32_t max_depth, uint32_t exact_clip, int *all_ccw)
{
    prc_vec2 uv[MAX_LOOP + 1];
    prc_loop_samples loop;
    prc_vec2 *verts = NULL;
    uint32_t *tris = NULL;
    uint32_t nv = 0, nt = 0, vcap = 0, tcap = 0, t, i;
    double area = 0.0;

    for (i = 0; i < n; i++)
        uv[i] = loop_pts[i];
    uv[n] = loop_pts[0];
    memset(&loop, 0, sizeof loop);
    loop.num_samples = n + 1;
    loop.uv_samples = uv;
    loop.is_outer_loop = 1;

    PRC_ASSERT_EQ(prc_subdivide_trim_boundary_triangle_ex(ctx, 1, &loop, pt(0.0, 0.0), pt(1.0, 0.0), pt(0.0, 1.0),
        0, max_depth, &verts, &nv, &vcap, &tris, &nt, &tcap, exact_clip), 0);
    *all_ccw = 1;
    for (t = 0; t < nt; t++)
    {
        prc_vec2 a = verts[tris[t * 3]], b = verts[tris[t * 3 + 1]], c = verts[tris[t * 3 + 2]];
        double s = 0.5 * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));

        if (s <= 0.0)
            *all_ccw = 0;
        area += s;
    }
    prc_free(ctx, verts);
    prc_free(ctx, tris);
    return area;
}

int
main(void)
{
    prc_context *ctx;
    prc_vec2 kite[4], notch[7], strip[4];
    double a, expected, ex_x, ex_y, en_x, en_y;
    int ccw;

    PRC_TEST_BEGIN("trim_fringe_exact_clip");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* 1. A convex corner of the region pokes through the long edge, all three triangle corners outside it.
          The loop is anticlockwise: (0.3,0.3) is the corner inside the triangle. */
    kite[0] = pt(0.3, 0.3);
    kite[1] = pt(2.0, -0.2);
    kite[2] = pt(2.0, 2.0);
    kite[3] = pt(-0.2, 2.0);
    en_x = -0.2 + 0.5 * (2.0 / 3.0);
    en_y = 2.0 - 1.7 * (2.0 / 3.0);
    ex_x = 0.3 + 1.7 * (1.0 / 3.0);
    ex_y = 0.3 - 0.5 * (1.0 / 3.0);
    expected = 0.5 * fabs((ex_x - en_x) * (0.3 - en_y) - (0.3 - en_x) * (ex_y - en_y));
    a = fill_area(ctx, kite, 4, 0, 1, &ccw);
    PRC_ASSERT(ccw);
    PRC_ASSERT(fabs(a - expected) < 1e-9);
    PRC_ASSERT(expected > 0.14 && expected < 0.15);
    /* without the clip the piece is not cut exactly: it is dropped at depth 0 and split once more
       (PRC_TRIM_EXTRA_DEPTH) into pieces that follow the edges of whole pieces */
    a = fill_area(ctx, kite, 4, 0, 0, &ccw);
    PRC_ASSERT(fabs(a - expected) > 1e-6);
    /* the clip does not depend on the depth */
    a = fill_area(ctx, kite, 4, 3, 1, &ccw);
    PRC_ASSERT(ccw);
    PRC_ASSERT(fabs(a - expected) < 1e-9);

    /* 2. All three corners inside; a thin notch from the left whose tip (0.2,0.5) is inside the triangle,
          entering and leaving through the same edge, x = 0 */
    notch[0] = pt(-1.0, -1.0);
    notch[1] = pt(2.0, -1.0);
    notch[2] = pt(2.0, 2.0);
    notch[3] = pt(-1.0, 2.0);
    notch[4] = pt(-1.0, 0.8);
    notch[5] = pt(0.2, 0.5);
    notch[6] = pt(-1.0, 0.2);
    /* the wedge cut from the triangle: (0,0.55) (0.2,0.5) (0,0.45), area 0.5 * 0.1 * 0.2 */
    expected = 0.5 - 0.5 * 0.1 * 0.2;
    a = fill_area(ctx, notch, 7, 0, 1, &ccw);
    PRC_ASSERT(ccw);
    PRC_ASSERT(fabs(a - expected) < 1e-9);
    /* without the clip the piece is split once more at depth 0 (PRC_TRIM_EXTRA_DEPTH) because the notch passes
       through it, which on its own gets within a twentieth of the area here */
    a = fill_area(ctx, notch, 7, 0, 0, &ccw);
    PRC_ASSERT(ccw);
    PRC_ASSERT(fabs(a - expected) < 0.05 * expected);

    /* 3. A strip 0.2 < y < 0.4 across the triangle: two separate chains, so the clip does not apply and
          the piece is split as before. Its true area inside the triangle is 0.14. */
    strip[0] = pt(-1.0, 0.2);
    strip[1] = pt(2.0, 0.2);
    strip[2] = pt(2.0, 0.4);
    strip[3] = pt(-1.0, 0.4);
    a = fill_area(ctx, strip, 4, 6, 1, &ccw);
    PRC_ASSERT(ccw);
    PRC_ASSERT(fabs(a - 0.14) < 0.14 * 0.05);
    /* and with the clip off it is the same: the clip changes nothing where it does not apply */
    PRC_ASSERT(fabs(fill_area(ctx, strip, 4, 6, 0, &ccw) - a) < 1e-12);

    prc_release_context(ctx);
    PRC_TEST_END;
}
