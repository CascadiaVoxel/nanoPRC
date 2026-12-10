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

/* The stitch of a trimmed face's mesh to its loops (prc_tessellation_exact_geom_stitch.c): the pull of a vertex
   onto a loop's polyline, the undoing of a pull that turns or tilts a triangle, and the insertion of the loop
   points into the mesh.

   The meshes are flat (z = 0, uv = x y) with their normals up, so every area and every orientation can be
   worked out by eye. */
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_context.h"
#include "prc_tessellation_exact_geom.h"

static prc_vec2
v2(double x, double y)
{
    prc_vec2 p;

    p.x = x;
    p.y = y;
    return p;
}

static prc_vec3
v3(double x, double y, double z)
{
    prc_vec3 p;

    p.x = x;
    p.y = y;
    p.z = z;
    return p;
}

static int
normal_up(void *user, double u, double v, prc_vec3 *normal)
{
    (void)user;
    (void)u;
    (void)v;
    *normal = v3(0.0, 0.0, 1.0);
    return 0;
}

/* A closed loop of n distinct points (the first is repeated at the end), in uv and in 3D (z = 0) with the 3D
   points the uv ones times scale */
static prc_loop_samples
make_loop(prc_context *ctx, const double *xy, uint32_t n, double scale)
{
    prc_loop_samples loop;
    uint32_t i;

    memset(&loop, 0, sizeof loop);
    loop.num_samples = n + 1;
    loop.samples = (prc_vec3 *)prc_calloc(ctx, n + 1, sizeof(prc_vec3));
    loop.uv_samples = (prc_vec2 *)prc_calloc(ctx, n + 1, sizeof(prc_vec2));
    for (i = 0; i <= n; i++)
    {
        uint32_t k = i % n;

        loop.uv_samples[i] = v2(xy[k * 2], xy[k * 2 + 1]);
        loop.samples[i] = v3(xy[k * 2] * scale, xy[k * 2 + 1] * scale, 0.0);
    }
    loop.is_outer_loop = 1;
    return loop;
}

static void
free_loop(prc_context *ctx, prc_loop_samples *loop)
{
    prc_free(ctx, loop->samples);
    prc_free(ctx, loop->uv_samples);
}

/* The twice-signed area of triangle t of the mesh, in the plane */
static double
tri_area2(const prc_exact_geom_tess_data *td, uint32_t t)
{
    const float *a = td->vertices[td->triangles[t * 3]].position;
    const float *b = td->vertices[td->triangles[t * 3 + 1]].position;
    const float *c = td->vertices[td->triangles[t * 3 + 2]].position;

    return ((double)b[0] - a[0]) * ((double)c[1] - a[1]) - ((double)c[0] - a[0]) * ((double)b[1] - a[1]);
}

static double
total_area(const prc_exact_geom_tess_data *td, int *all_ccw)
{
    double sum = 0.0;
    uint32_t t;

    *all_ccw = 1;
    for (t = 0; t < td->number_of_triangles; t++)
    {
        double a2 = tri_area2(td, t);

        if (a2 <= 0.0)
            *all_ccw = 0;
        sum += 0.5 * a2;
    }
    return sum;
}

/* A mesh of nx by ny unit cells, two triangles each, counter-clockwise, flat, with the uv of every vertex. The
   uv array has room for extra more. */
static void
make_grid(prc_context *ctx, uint32_t nx, uint32_t ny, uint32_t extra, prc_exact_geom_tess_data *td, prc_vec2 **uv)
{
    uint32_t i, j, nv = (nx + 1) * (ny + 1), nt = nx * ny * 2, t = 0;

    memset(td, 0, sizeof *td);
    td->number_of_vertices = nv;
    td->number_of_triangles = nt;
    td->vertices = (prc_exact_geom_vertex *)prc_calloc(ctx, nv, sizeof(prc_exact_geom_vertex));
    td->triangles = (uint32_t *)prc_calloc(ctx, (size_t)nt * 3, sizeof(uint32_t));
    *uv = (prc_vec2 *)prc_calloc(ctx, (size_t)nv + extra, sizeof(prc_vec2));
    for (j = 0; j <= ny; j++)
        for (i = 0; i <= nx; i++)
        {
            uint32_t v = j * (nx + 1) + i;

            td->vertices[v].position[0] = (float)i;
            td->vertices[v].position[1] = (float)j;
            td->vertices[v].normal[2] = 1.0f;
            (*uv)[v] = v2((double)i, (double)j);
        }
    for (j = 0; j < ny; j++)
        for (i = 0; i < nx; i++)
        {
            uint32_t v00 = j * (nx + 1) + i, v10 = v00 + 1, v01 = v00 + (nx + 1), v11 = v01 + 1;

            td->triangles[t * 3 + 0] = v00; td->triangles[t * 3 + 1] = v10; td->triangles[t * 3 + 2] = v11; t++;
            td->triangles[t * 3 + 0] = v00; td->triangles[t * 3 + 1] = v11; td->triangles[t * 3 + 2] = v01; t++;
        }
}

static void
free_mesh(prc_context *ctx, prc_exact_geom_tess_data *td, prc_vec2 *uv)
{
    prc_free(ctx, td->vertices);
    prc_free(ctx, td->triangles);
    prc_free(ctx, uv);
}

int
main(void)
{
    prc_context *ctx;

    PRC_TEST_BEGIN("test_trim_stitch");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* ---- The pull: a point on a loop segment goes onto the loop's 3D polyline ---- */
    {
        /* the unit square in uv, ten times as big in 3D */
        const double sq[8] = { 0.0, 0.0, 1.0, 0.0, 1.0, 1.0, 0.0, 1.0 };
        prc_loop_samples loop = make_loop(ctx, sq, 4, 10.0);
        prc_loop_segment_index *index = prc_loop_segment_index_new(ctx, 1, &loop, NULL);
        prc_vec3 on;

        PRC_ASSERT_NOT_NULL(index);
        PRC_ASSERT(prc_loop_segment_index_pull(index, v2(0.5, 0.0), &on));
        PRC_ASSERT(fabs(on.x - 5.0) < 1e-12 && fabs(on.y) < 1e-12 && fabs(on.z) < 1e-12);
        PRC_ASSERT(prc_loop_segment_index_pull(index, v2(1.0, 0.25), &on));
        PRC_ASSERT(fabs(on.x - 10.0) < 1e-12 && fabs(on.y - 2.5) < 1e-12);
        /* within 1e-6 of the segment counts as on it; 1e-4 off does not; inside the square does not */
        PRC_ASSERT(prc_loop_segment_index_pull(index, v2(0.5, 5e-7), &on));
        PRC_ASSERT(!prc_loop_segment_index_pull(index, v2(0.5, 1e-4), &on));
        PRC_ASSERT(!prc_loop_segment_index_pull(index, v2(0.5, 0.5), &on));
        /* far outside the box of the loop */
        PRC_ASSERT(!prc_loop_segment_index_pull(index, v2(-30.0, 40.0), &on));
        prc_loop_segment_index_free(ctx, index);
        free_loop(ctx, &loop);
        /* no loop, no index */
        PRC_ASSERT(prc_loop_segment_index_new(ctx, 0, NULL, NULL) == NULL);
    }

    /* ---- Undoing a pull that turns or tilts a triangle ---- */
    {
        prc_exact_geom_vertex vv[3];
        float surface[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
        uint8_t pulled[3];
        const uint32_t tri[3] = { 0, 1, 2 };
        uint32_t back, k;

        for (k = 0; k < 3; k++)
        {
            memset(&vv[k], 0, sizeof vv[k]);
            vv[k].position[0] = surface[k * 3];
            vv[k].position[1] = surface[k * 3 + 1];
            vv[k].position[2] = surface[k * 3 + 2];
            vv[k].normal[2] = 1.0f;
        }
        /* a pull that keeps the triangle facing up stays */
        vv[2].position[1] = 1.001f;
        pulled[0] = 0; pulled[1] = 0; pulled[2] = 1;
        back = prc_stitch_revert_bad_pulls(vv, surface, pulled, tri, 1);
        PRC_ASSERT_EQ(back, 0);
        PRC_ASSERT_EQ(pulled[2], 1);
        vv[2].position[2] = 0.1f;   /* a small tilt stays */
        back = prc_stitch_revert_bad_pulls(vv, surface, pulled, tri, 1);
        PRC_ASSERT_EQ(back, 0);
        /* a pull that turns it round is undone, and the flag cleared */
        vv[2].position[0] = 0.0f; vv[2].position[1] = -1.0f; vv[2].position[2] = 0.0f;
        back = prc_stitch_revert_bad_pulls(vv, surface, pulled, tri, 1);
        PRC_ASSERT_EQ(back, 1);
        PRC_ASSERT_EQ(pulled[2], 0);
        PRC_ASSERT(vv[2].position[1] == 1.0f && vv[2].position[2] == 0.0f);
        /* a pull that tilts it past 30 degrees is undone */
        pulled[2] = 1;
        vv[2].position[1] = 1.0f; vv[2].position[2] = 1.0f;
        back = prc_stitch_revert_bad_pulls(vv, surface, pulled, tri, 1);
        PRC_ASSERT_EQ(back, 1);
        PRC_ASSERT(vv[2].position[2] == 0.0f);
        /* a triangle that faces its vertex normals only moderately (60 degrees off) is undone when it is turned
           round, though it was never well enough facing to be judged on tilt */
        for (k = 0; k < 3; k++)
        {
            vv[k].position[0] = surface[k * 3];
            vv[k].position[1] = surface[k * 3 + 1];
            vv[k].position[2] = surface[k * 3 + 2];
            vv[k].normal[0] = 0.0f;
            vv[k].normal[1] = 0.866f;
            vv[k].normal[2] = 0.5f;
        }
        pulled[2] = 1;
        vv[2].position[0] = 0.0f; vv[2].position[1] = -1.0f;
        back = prc_stitch_revert_bad_pulls(vv, surface, pulled, tri, 1);
        PRC_ASSERT_EQ(back, 1);
        PRC_ASSERT(vv[2].position[1] == 1.0f);
        /* a triangle with no pulled vertex is not looked at */
        vv[2].position[1] = -1.0f;
        pulled[2] = 0;
        back = prc_stitch_revert_bad_pulls(vv, surface, pulled, tri, 1);
        PRC_ASSERT_EQ(back, 0);
        PRC_ASSERT(vv[2].position[1] == -1.0f);
    }

    /* ---- The insertion of loop points ---- */
    {
        prc_exact_geom_tess_data td;
        prc_vec2 *uv;
        prc_loop_samples loop;
        uint32_t inserted = 0;
        int ccw;

        /* A point just outside the bottom edge of the unit square becomes a vertex; the vertices of the loop that
           the mesh has are left alone. */
        {
            const double xy[8] = { 0.5, -0.001, 1.0, 0.0, 1.0, 1.0, 0.0, 1.0 };

            make_grid(ctx, 1, 1, 8, &td, &uv);
            loop = make_loop(ctx, xy, 4, 1.0);
            PRC_ASSERT_EQ(prc_stitch_insert_loop_points(ctx, 1, &loop, NULL, 0.01, normal_up, NULL,
                uv, 4 + 8, &td, &inserted), 0);
            PRC_ASSERT_EQ(inserted, 1);
            PRC_ASSERT_EQ(td.number_of_vertices, 5);
            PRC_ASSERT_EQ(td.number_of_triangles, 3);
            PRC_ASSERT(fabs(td.vertices[4].position[0] - 0.5f) < 1e-6 && fabs(td.vertices[4].position[1] + 0.001f) < 1e-6);
            PRC_ASSERT(td.vertices[4].normal[2] == 1.0f);
            /* the unit square and the sliver below its bottom edge, every triangle still counter-clockwise */
            PRC_ASSERT(fabs(total_area(&td, &ccw) - (1.0 + 0.5 * 1.0 * 0.001)) < 1e-6);
            PRC_ASSERT(ccw);
            free_mesh(ctx, &td, uv);
            free_loop(ctx, &loop);
        }

        /* Two points on one edge: the second is put into the piece of the edge the first left it */
        {
            const double xy[8] = { 0.25, -0.001, 0.75, -0.001, 1.0, 1.0, 0.0, 1.0 };

            make_grid(ctx, 1, 1, 8, &td, &uv);
            loop = make_loop(ctx, xy, 4, 1.0);
            PRC_ASSERT_EQ(prc_stitch_insert_loop_points(ctx, 1, &loop, NULL, 0.01, normal_up, NULL,
                uv, 4 + 8, &td, &inserted), 0);
            PRC_ASSERT_EQ(inserted, 2);
            PRC_ASSERT_EQ(td.number_of_vertices, 6);
            PRC_ASSERT_EQ(td.number_of_triangles, 4);
            (void)total_area(&td, &ccw);
            PRC_ASSERT(ccw);
            free_mesh(ctx, &td, uv);
            free_loop(ctx, &loop);
        }

        /* A point farther from the nearest edge than the limit is not put in */
        {
            const double xy[8] = { 0.5, -0.5, 1.0, 0.0, 1.0, 1.0, 0.0, 1.0 };

            make_grid(ctx, 1, 1, 8, &td, &uv);
            loop = make_loop(ctx, xy, 4, 1.0);
            PRC_ASSERT_EQ(prc_stitch_insert_loop_points(ctx, 1, &loop, NULL, 0.01, normal_up, NULL,
                uv, 4 + 8, &td, &inserted), 0);
            PRC_ASSERT_EQ(inserted, 0);
            PRC_ASSERT_EQ(td.number_of_vertices, 4);
            PRC_ASSERT_EQ(td.number_of_triangles, 2);
            free_mesh(ctx, &td, uv);
            free_loop(ctx, &loop);
        }

        /* A point whose split would turn a triangle round is not put in: a single triangle (0,0) (1,0) (0,1), and
           a point at (-0.2,-0.01), past the corner (0,0): the triangle (a, P, c) would face down. */
        {
            const double xy[8] = { -0.2, -0.01, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };

            make_grid(ctx, 1, 1, 8, &td, &uv);
            /* make it one triangle: drop the second */
            td.number_of_triangles = 1;
            td.triangles[0] = 0; td.triangles[1] = 1; td.triangles[2] = 2;
            td.number_of_vertices = 4;
            loop = make_loop(ctx, xy, 4, 1.0);
            PRC_ASSERT_EQ(prc_stitch_insert_loop_points(ctx, 1, &loop, NULL, 1.0, normal_up, NULL,
                uv, 4 + 8, &td, &inserted), 0);
            PRC_ASSERT_EQ(inserted, 0);
            PRC_ASSERT_EQ(td.number_of_triangles, 1);
            free_mesh(ctx, &td, uv);
            free_loop(ctx, &loop);
        }

        /* Many points on a big mesh: a loop along the bottom edge of a 100 by 100 mesh, a point in the middle of
           each of its cells, all put in. (A search over every edge for every point would be a 10-fold of the
           points by the edges; this checks the answer, and the time is the test run's.) */
        {
            const uint32_t n = 100;
            double *xy = (double *)prc_calloc(ctx, (size_t)n * 2 + 8, sizeof(double));
            uint32_t i;

            for (i = 0; i < n; i++)
            {
                xy[i * 2] = (double)i + 0.5;
                xy[i * 2 + 1] = -0.001;
            }
            make_grid(ctx, n, n, n + 1, &td, &uv);
            loop = make_loop(ctx, xy, n, 1.0);
            PRC_ASSERT_EQ(prc_stitch_insert_loop_points(ctx, 1, &loop, NULL, 0.01, normal_up, NULL,
                uv, (n + 1) * (n + 1) + n + 1, &td, &inserted), 0);
            PRC_ASSERT_EQ(inserted, n);
            PRC_ASSERT_EQ(td.number_of_vertices, (n + 1) * (n + 1) + n);
            PRC_ASSERT_EQ(td.number_of_triangles, n * n * 2 + n);
            PRC_ASSERT(fabs(total_area(&td, &ccw) - ((double)n * n + 0.5 * 0.001 * n)) < 1e-4);
            PRC_ASSERT(ccw);
            free_mesh(ctx, &td, uv);
            free_loop(ctx, &loop);
            prc_free(ctx, xy);
        }

        /* Nothing to do: no uv room for the points means the mesh is left as it is */
        {
            const double xy[8] = { 0.5, -0.001, 1.0, 0.0, 1.0, 1.0, 0.0, 1.0 };

            make_grid(ctx, 1, 1, 0, &td, &uv);
            loop = make_loop(ctx, xy, 4, 1.0);
            PRC_ASSERT_EQ(prc_stitch_insert_loop_points(ctx, 1, &loop, NULL, 0.01, normal_up, NULL,
                uv, 4, &td, &inserted), 0);
            PRC_ASSERT_EQ(inserted, 0);
            PRC_ASSERT_EQ(td.number_of_vertices, 4);
            free_mesh(ctx, &td, uv);
            free_loop(ctx, &loop);
        }
    }

    prc_release_context(ctx);
    PRC_TEST_END;
}
