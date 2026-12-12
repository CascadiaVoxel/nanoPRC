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

/* A planar face whose region is a sliver collapsed to a line. In the compressed files of prc-db (for example
   gator_w_den_full_transp_comments, smallBMS and Release-to-Manufacturing_Prendergast) a face can have a loop of two
   coedges that are the same straight segment, from A to B and from B back to A. With its first point repeated
   at the end the loop has three samples and only two distinct points, so it bounds no area.

   1. A sliver beside a region with area: the sliver is left out and the square is triangulated. Before, the
      triangulation failed with "No usable outer loop", and with it the face and the whole part.
   2. A face with nothing but a sliver keeps the failure: the face is not made up. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

static void
make_loop(prc_loop_samples *loop, const double *xy, uint32_t n)
{
    uint32_t i;

    memset(loop, 0, sizeof *loop);
    loop->num_samples = n;
    loop->uv_samples = (prc_vec2 *)calloc(n, sizeof(prc_vec2));
    for (i = 0; i < n; i++)
    {
        loop->uv_samples[i].x = xy[2 * i];
        loop->uv_samples[i].y = xy[2 * i + 1];
    }
    loop->is_outer_loop = 1;
}

static double
triangles_area(const prc_vec2 *verts, const uint32_t *tris, uint32_t num_tris)
{
    uint32_t t;
    double sum = 0.0;

    for (t = 0; t < num_tris; t++)
    {
        prc_vec2 a = verts[tris[t * 3]], b = verts[tris[t * 3 + 1]], c = verts[tris[t * 3 + 2]];

        sum += 0.5 * fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    }
    return sum;
}

int
main(void)
{
    static const double square[10] = { 0, 0, 4, 0, 4, 4, 0, 4, 0, 0 };
    static const double sliver[6] = { 10, 10, 11, 10, 10, 10 };
    prc_context *ctx = prc_api_new_context(NULL);
    prc_loop_samples loops[2];
    prc_vec2 *verts = NULL;
    uint32_t *tris = NULL;
    uint32_t nv = 0, nt = 0, i;
    int rc;

    PRC_TEST_BEGIN("planar_sliver_region");
    PRC_ASSERT_NOT_NULL(ctx);

    /* 1. square and sliver, both outer, the sliver first and then last */
    for (i = 0; i < 2; i++)
    {
        make_loop(&loops[i], square, 5);
        make_loop(&loops[1 - i], sliver, 3);
        verts = NULL;
        tris = NULL;
        rc = prc_triangulate_planar_regions(ctx, 2, loops, &verts, &nv, &tris, &nt);
        PRC_ASSERT(rc >= 0);
        PRC_ASSERT(nt >= 2);
        PRC_ASSERT_NEAR(triangles_area(verts, tris, nt), 16.0, 1e-9);
        prc_free(ctx, verts);
        prc_free(ctx, tris);
    }

    /* 2. a sliver alone */
    make_loop(&loops[0], sliver, 3);
    rc = prc_triangulate_planar_regions(ctx, 1, loops, &verts, &nv, &tris, &nt);
    PRC_ASSERT(rc < 0);

    PRC_TEST_END;
}
