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

/* prc_subdivide_trim_boundary_triangle fills the part of a uv triangle inside a trim loop. Here the
   loop is a circle in the unit square and the square is the two triangles of one grid cell. The
   pieces must cover the circle's area, with the edge of the face on the loop: every corner of a
   piece is inside the loop or on it, never outside (a staircase leaves corners outside, up to a
   piece's width away). Every piece keeps the winding of the triangle it came from. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

#define PI 3.14159265358979323846
#define LOOP_POINTS 256
#define DEPTH 6

static double
dist_to_loop(const prc_vec2 *uv, uint32_t count, prc_vec2 q)
{
    double best = 1e300;
    uint32_t i;

    for (i = 0; i < count; i++)
    {
        prc_vec2 a = uv[i], b = uv[(i + 1) % count];
        double dx = b.x - a.x, dy = b.y - a.y;
        double t = ((q.x - a.x) * dx + (q.y - a.y) * dy) / (dx * dx + dy * dy);
        double px, py, d;

        if (t < 0.0)
            t = 0.0;
        if (t > 1.0)
            t = 1.0;
        px = a.x + t * dx;
        py = a.y + t * dy;
        d = sqrt((q.x - px) * (q.x - px) + (q.y - py) * (q.y - py));
        if (d < best)
            best = d;
    }
    return best;
}

static int
inside_polygon(const prc_vec2 *uv, uint32_t count, prc_vec2 q)
{
    uint32_t i, j;
    int c = 0;

    for (i = 0, j = count - 1; i < count; j = i++)
    {
        if (((uv[i].y > q.y) != (uv[j].y > q.y)) &&
            (q.x < (uv[j].x - uv[i].x) * (q.y - uv[i].y) / (uv[j].y - uv[i].y) + uv[i].x))
            c = !c;
    }
    return c;
}

int
main(void)
{
    prc_context *ctx;
    prc_loop_samples loop;
    prc_vec2 uv[LOOP_POINTS + 1];
    prc_vec2 c00, c10, c11, c01, q, nearest;
    prc_vec2 *verts = NULL;
    uint32_t *tris = NULL;
    uint32_t nv = 0, vcap = 0, nt = 0, tcap = 0, i, t;
    double poly_area = 0.0, area = 0.0, worst_outside = 0.0;
    int all_ccw = 1;

    PRC_TEST_BEGIN("trim_fringe_subdivide");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT(ctx != NULL);

    /* A circle of radius 0.4 about the middle of the unit square, anticlockwise, closed by
       repeating its first point */
    for (i = 0; i <= LOOP_POINTS; i++)
    {
        double a = 2.0 * PI * (double)(i % LOOP_POINTS) / (double)LOOP_POINTS;

        uv[i].x = 0.5 + 0.4 * cos(a);
        uv[i].y = 0.5 + 0.4 * sin(a);
    }
    for (i = 0; i < LOOP_POINTS; i++)
        poly_area += 0.5 * (uv[i].x * uv[i + 1].y - uv[i + 1].x * uv[i].y);
    memset(&loop, 0, sizeof loop);
    loop.num_samples = LOOP_POINTS + 1;
    loop.uv_samples = uv;
    loop.is_outer_loop = 1;

    /* The nearest point of the loop to a point below it is the bottom of the circle */
    q.x = 0.5;
    q.y = 0.0;
    PRC_ASSERT_EQ(prc_nearest_point_on_trim_loops(1, &loop, q, &nearest), 1);
    PRC_ASSERT(fabs(nearest.x - 0.5) < 1e-9 && fabs(nearest.y - 0.1) < 1e-9);

    /* The cell, as the two anticlockwise triangles the grid makes of it */
    c00.x = 0.0; c00.y = 0.0;
    c10.x = 1.0; c10.y = 0.0;
    c11.x = 1.0; c11.y = 1.0;
    c01.x = 0.0; c01.y = 1.0;
    PRC_ASSERT_EQ(prc_subdivide_trim_boundary_triangle(ctx, 1, &loop, c00, c10, c11, 0, DEPTH,
        &verts, &nv, &vcap, &tris, &nt, &tcap), 0);
    PRC_ASSERT_EQ(prc_subdivide_trim_boundary_triangle(ctx, 1, &loop, c00, c11, c01, 0, DEPTH,
        &verts, &nv, &vcap, &tris, &nt, &tcap), 0);
    PRC_ASSERT(nt > 0);

    for (t = 0; t < nt; t++)
    {
        prc_vec2 a = verts[tris[t * 3]], b = verts[tris[t * 3 + 1]], c = verts[tris[t * 3 + 2]];
        double s = 0.5 * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));

        if (s <= 0.0)
            all_ccw = 0;
        area += s;
    }
    for (i = 0; i < nv; i++)
    {
        if (!inside_polygon(uv, LOOP_POINTS, verts[i]))
        {
            double d = dist_to_loop(uv, LOOP_POINTS, verts[i]);

            if (d > worst_outside)
                worst_outside = d;
        }
    }

    PRC_ASSERT(all_ccw);
    /* No corner off the loop on the outside (the pieces at depth 6 are 1/64 wide) */
    PRC_ASSERT(worst_outside < 1e-9);
    /* The pieces cover the loop: the area left between the loop and the chords joining the
       corners moved onto it is far smaller than a staircase of 1/64 pieces would leave */
    PRC_ASSERT(fabs(area - poly_area) < 2e-3 * poly_area);
    /* Pieces only get small along the loop: far fewer than 2 * 4^6 */
    PRC_ASSERT(nt < 3000);

    prc_free(ctx, verts);
    prc_free(ctx, tris);
    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    PRC_TEST_END;
}
