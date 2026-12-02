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

/* The fringe of a trimmed curved face is ear-clipped in uv, which can leave long thin triangles,
   and a triangle thin enough that the surface bends across it by more than its width faces
   backwards in 3D. Two diagonal swaps deal with them:
   - prc_swap_fringe_diagonals_delaunay swaps towards a Delaunay triangulation in uv scaled to
     lengths on the surface;
   - prc_swap_reversed_fringe_diagonals swaps a backwards triangle's diagonal with a neighbour's
     where both new triangles face the way the surface does.
   The test checks on a four-sided patch, as two triangles, that:
   - the long diagonal of a thin quad is swapped for the short one, and not when the scale makes
     the short one long, and never along an edge three triangles have;
   - a backwards triangle is swapped so both face out, with the corners kept as separate copies
     per triangle (matched by uv), and is left alone when the sign says the face is written out
     reversed and the swap would not help, and copies at -0 and +0 match;
   - the edges only one triangle has (the patch's outline) are the same after every swap, and
     every triangle still runs counter-clockwise in uv. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

static double area2(const prc_vec2 *uv, const uint32_t *t)
{
    prc_vec2 a = uv[t[0]], b = uv[t[1]], c = uv[t[2]];

    return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
}

static int same_uv(prc_vec2 p, prc_vec2 q)
{
    return p.x == q.x && p.y == q.y;
}

/* Whether some triangle has the edge p-q (either way round, matched by uv) */
static int has_edge(const prc_vec2 *uv, const uint32_t *tris, uint32_t num_tris, prc_vec2 p, prc_vec2 q)
{
    uint32_t t, k;

    for (t = 0; t < num_tris; t++)
        for (k = 0; k < 3; k++)
        {
            prc_vec2 a = uv[tris[t * 3 + k]], b = uv[tris[t * 3 + (k + 1) % 3]];

            if ((same_uv(a, p) && same_uv(b, q)) || (same_uv(a, q) && same_uv(b, p)))
                return 1;
        }
    return 0;
}

/* The patch a, b, c, d keeps its four outline edges and every triangle runs counter-clockwise */
static int check_patch(const prc_vec2 *uv, const uint32_t *tris, uint32_t num_tris,
    prc_vec2 a, prc_vec2 b, prc_vec2 c, prc_vec2 d)
{
    uint32_t t;

    for (t = 0; t < num_tris; t++)
        PRC_ASSERT(area2(uv, &tris[t * 3]) > 0.0);
    PRC_ASSERT(has_edge(uv, tris, num_tris, a, b));
    PRC_ASSERT(has_edge(uv, tris, num_tris, b, c));
    PRC_ASSERT(has_edge(uv, tris, num_tris, c, d));
    PRC_ASSERT(has_edge(uv, tris, num_tris, d, a));
    return 0;
}

/* Whether the triangle faces along +z, the corners' normal here, times sign */
static int faces_up(const prc_exact_geom_vertex *v, const uint32_t *t, double sign)
{
    const float *p0 = v[t[0]].position, *p1 = v[t[1]].position, *p2 = v[t[2]].position;
    double cz = ((double)p1[0] - p0[0]) * ((double)p2[1] - p0[1]) - ((double)p1[1] - p0[1]) * ((double)p2[0] - p0[0]);

    return sign * cz > 0.0;
}

static void set_vertex(prc_exact_geom_vertex *v, float x, float y)
{
    memset(v, 0, sizeof(*v));
    v->position[0] = x;
    v->position[1] = y;
    v->normal[2] = 1.0f;
}

int main(void)
{
    prc_context *ctx;
    uint32_t swaps;

    PRC_TEST_BEGIN("fringe_swap_diagonals");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT(ctx != NULL);

    /* A thin quad split along its long diagonal a-c */
    {
        prc_vec2 uv[4];
        uint32_t tris[6] = { 0, 1, 2, 0, 2, 3 };

        uv[0].x = 0.0; uv[0].y = 0.0;
        uv[1].x = 1.0; uv[1].y = -0.1;
        uv[2].x = 2.0; uv[2].y = 0.0;
        uv[3].x = 1.0; uv[3].y = 0.1;

        PRC_ASSERT_EQ(prc_swap_fringe_diagonals_delaunay(ctx, uv, tris, 2, 1.0, 1.0, &swaps), 0);
        PRC_ASSERT_EQ(swaps, 1);
        PRC_ASSERT(has_edge(uv, tris, 2, uv[1], uv[3]));
        PRC_ASSERT(!has_edge(uv, tris, 2, uv[0], uv[2]));
        PRC_ASSERT_EQ(check_patch(uv, tris, 2, uv[0], uv[1], uv[2], uv[3]), 0);

        /* swapping again finds nothing to do */
        PRC_ASSERT_EQ(prc_swap_fringe_diagonals_delaunay(ctx, uv, tris, 2, 1.0, 1.0, &swaps), 0);
        PRC_ASSERT_EQ(swaps, 0);

        /* where a step in v is 100 times as long on the surface as one in u, b-d is the long
           diagonal there, and a-c is kept */
        tris[0] = 0; tris[1] = 1; tris[2] = 2;
        tris[3] = 0; tris[4] = 2; tris[5] = 3;
        PRC_ASSERT_EQ(prc_swap_fringe_diagonals_delaunay(ctx, uv, tris, 2, 1.0, 100.0, &swaps), 0);
        PRC_ASSERT_EQ(swaps, 0);
        PRC_ASSERT(has_edge(uv, tris, 2, uv[0], uv[2]));
        PRC_ASSERT_EQ(check_patch(uv, tris, 2, uv[0], uv[1], uv[2], uv[3]), 0);
    }

    /* The same thin quad with a third triangle on a-c: an edge more than two triangles have is
       never swapped */
    {
        prc_vec2 uv[5];
        uint32_t tris[9] = { 0, 1, 2, 0, 2, 3, 2, 0, 4 };
        uint32_t start[9];

        uv[0].x = 0.0; uv[0].y = 0.0;
        uv[1].x = 1.0; uv[1].y = -0.1;
        uv[2].x = 2.0; uv[2].y = 0.0;
        uv[3].x = 1.0; uv[3].y = 0.1;
        uv[4].x = 1.0; uv[4].y = 0.2;
        memcpy(start, tris, sizeof(tris));

        PRC_ASSERT_EQ(prc_swap_fringe_diagonals_delaunay(ctx, uv, tris, 3, 1.0, 1.0, &swaps), 0);
        PRC_ASSERT_EQ(swaps, 0);
        PRC_ASSERT(memcmp(tris, start, sizeof(tris)) == 0);
    }

    /* A unit square in uv split along a-c, whose corner c lies at (2, -0.5) in 3D: the triangle
       a, b, c faces down though its corners' normals face up. Each triangle keeps its own copies
       of the corners */
    {
        prc_vec2 uv[6];
        prc_exact_geom_vertex v[6];
        uint32_t tris[6] = { 0, 1, 2, 3, 4, 5 };
        uint32_t start[6];
        prc_vec2 a, b, c, d;

        a.x = 0.0; a.y = 0.0;
        b.x = 1.0; b.y = 0.0;
        c.x = 1.0; c.y = 1.0;
        d.x = 0.0; d.y = 1.0;
        uv[0] = a; uv[1] = b; uv[2] = c;
        uv[3] = a; uv[4] = c; uv[5] = d;
        set_vertex(&v[0], 0.0f, 0.0f);
        set_vertex(&v[1], 1.0f, 0.0f);
        set_vertex(&v[2], 2.0f, -0.5f);
        set_vertex(&v[3], 0.0f, 0.0f);
        set_vertex(&v[4], 2.0f, -0.5f);
        set_vertex(&v[5], 0.0f, 1.0f);
        memcpy(start, tris, sizeof(tris));

        PRC_ASSERT(!faces_up(v, &tris[0], 1.0));
        PRC_ASSERT(faces_up(v, &tris[3], 1.0));

        /* written out reversed, it is a, c, d that faces backwards, and no swap helps */
        PRC_ASSERT_EQ(prc_swap_reversed_fringe_diagonals(ctx, uv, v, tris, 2, -1.0, &swaps), 0);
        PRC_ASSERT_EQ(swaps, 0);
        PRC_ASSERT(memcmp(tris, start, sizeof(tris)) == 0);

        PRC_ASSERT_EQ(prc_swap_reversed_fringe_diagonals(ctx, uv, v, tris, 2, 1.0, &swaps), 0);
        PRC_ASSERT_EQ(swaps, 1);
        PRC_ASSERT(faces_up(v, &tris[0], 1.0));
        PRC_ASSERT(faces_up(v, &tris[3], 1.0));
        PRC_ASSERT(has_edge(uv, tris, 2, b, d));
        PRC_ASSERT(!has_edge(uv, tris, 2, a, c));
        PRC_ASSERT_EQ(check_patch(uv, tris, 2, a, b, c, d), 0);

        /* all facing out now, so nothing more is swapped */
        PRC_ASSERT_EQ(prc_swap_reversed_fringe_diagonals(ctx, uv, v, tris, 2, 1.0, &swaps), 0);
        PRC_ASSERT_EQ(swaps, 0);

        /* again from the start, with the second triangle's copy of a at -0 in u and v: it equals
           the first's +0, so the edge a-c is still shared and the swap is made */
        memcpy(tris, start, sizeof(tris));
        uv[3].x = -0.0; uv[3].y = -0.0;
        PRC_ASSERT_EQ(prc_swap_reversed_fringe_diagonals(ctx, uv, v, tris, 2, 1.0, &swaps), 0);
        PRC_ASSERT_EQ(swaps, 1);
        PRC_ASSERT(faces_up(v, &tris[0], 1.0));
        PRC_ASSERT(faces_up(v, &tris[3], 1.0));
    }

    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    PRC_TEST_END;
}
