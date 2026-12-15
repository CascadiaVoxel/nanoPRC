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

/* The blenddom files made by Datalogics for the TWG on 11 and 13 December 2026 (tests/fixtures/datalogics, with their
   README), and what Adobe Acrobat draws for each (the README's measurements). A Blend01 face whose own u and v domain
   does not match its curves' parameter ranges. Acrobat uses the face's domain as stored and holds each curve at its
   end point where v lies beyond that curve's range:

   control   v [0, 10], curves on [0, 10]: a cylinder of radius 2, z 0 to 10
   vnarrow   v [2, 8]: z 2 to 8
   vwide     v [0, 20]: z 0 to 10 and nothing above (both curves held, so the surface has no area there)
   uhalf     u [0, pi]: half the cylinder (y of 0 or more)
   unit      curves on [0, 1], v [0, 10]: a band, z 0 to 1
   r2-oshort origin curve ends at z 5, centre line at z 10: the cylinder to z 5, then sections leaning up to about z 15
   r2-cshort centre line ends at z 5, origin curve at z 10: an open rim at z 5 and a sheet leaning up to about z 10
   r2-tannull, r2-tanref0: the same surface (a tangent curve of identifier 0 is no tangent curve)

   The surface is tessellated into a grid, so an extent is checked with the room that a grid gives. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"

#ifndef PRC_TEST_FIXTURES_DIR
#define PRC_TEST_FIXTURES_DIR "tests/fixtures"
#endif
#define DL PRC_TEST_FIXTURES_DIR "/datalogics/"

typedef struct
{
    double min[3];
    double max[3];
    double max_radius; /* from the z axis */
    size_t count;
} extent;

/* The extent of the second exact geometry object (the first is the grey disc): the Blend01 face */
static void
subject_extent(const char *file, extent *e)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_api_data data;
    prc_api_product *tree = NULL;
    uint32_t np = 0, npr = 0, nm = 0, nt = 0, nl = 0, nx = 0, k, j, i, tess_count = 0, num_exact;
    prc_api_tess *exact;
    size_t v;
    int d;

    PRC_ASSERT_NOT_NULL(ctx);
    data = prc_api_open_contents(ctx, file);
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm) >= 0);
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm) >= 0);
    PRC_ASSERT(prc_api_get_number_tessellations(ctx, data, tree, &nt, &nl, &nx, 0) >= 0);
    PRC_ASSERT_EQ(nt, 0);
    PRC_ASSERT_EQ(nx, 2);
    num_exact = prc_api_get_number_exact_geom_objects(ctx, data);
    PRC_ASSERT_EQ(num_exact, 2);
    exact = (prc_api_tess *)calloc(num_exact, sizeof(prc_api_tess));
    PRC_ASSERT_NOT_NULL(exact);
    for (k = 0; k < num_exact; k++)
    {
        uint32_t num_shells = prc_api_get_number_exact_geom_shells(ctx, data, k);

        exact[k].num_shells = num_shells;
        exact[k].shells = (prc_api_shell *)calloc(num_shells ? num_shells : 1, sizeof(prc_api_shell));
        PRC_ASSERT_NOT_NULL(exact[k].shells);
        for (j = 0; j < num_shells; j++)
        {
            uint32_t num_faces = prc_api_get_number_exact_geom_faces(ctx, data, k, j);

            exact[k].shells[j].num_faces = num_faces;
            exact[k].shells[j].shell_faces = (prc_api_face *)calloc(num_faces ? num_faces : 1, sizeof(prc_api_face));
            PRC_ASSERT_NOT_NULL(exact[k].shells[j].shell_faces);
        }
    }
    for (k = 0; k < num_exact; k++)
        for (j = 0; j < (uint32_t)exact[k].num_shells; j++)
            for (i = 0; i < (uint32_t)exact[k].shells[j].num_faces; i++)
                PRC_ASSERT(prc_api_get_exact_geometry_tessellation_vertices(ctx, data, tree, k, j, i, tess_count++,
                    exact) >= 0);

    for (d = 0; d < 3; d++)
    {
        e->min[d] = 1e30;
        e->max[d] = -1e30;
    }
    e->max_radius = 0.0;
    e->count = 0;
    for (j = 0; j < (uint32_t)exact[1].num_shells; j++)
        for (i = 0; i < (uint32_t)exact[1].shells[j].num_faces; i++)
        {
            const prc_api_tess_vertex_buffer *b = &exact[1].shells[j].shell_faces[i].face_vertices;

            for (v = 0; v < b->num_vertices; v++)
            {
                const float *p = b->vertices[v].position;
                double r = sqrt((double)p[0] * p[0] + (double)p[1] * p[1]);

                for (d = 0; d < 3; d++)
                {
                    if (p[d] < e->min[d]) e->min[d] = p[d];
                    if (p[d] > e->max[d]) e->max[d] = p[d];
                }
                if (r > e->max_radius) e->max_radius = r;
                e->count++;
            }
        }
    PRC_ASSERT(e->count > 0);
    /* the process ends here; the context and the tessellations are not released one by one */
}

int
main(void)
{
    extent e, t;

    PRC_TEST_BEGIN("Datalogics blenddom files: Blend01 face domain and curve ranges");

    printf("  blenddom-control: the cylinder, z 0 to 10\n");
    subject_extent(DL "blenddom-control.prc", &e);
    PRC_ASSERT_NEAR(e.min[2], 0.0, 1e-4);
    PRC_ASSERT_NEAR(e.max[2], 10.0, 1e-4);
    PRC_ASSERT(e.max_radius > 1.9 && e.max_radius < 2.01);

    /* Taking v over the centre curve's range instead would give z 0 to 10 */
    printf("  blenddom-vnarrow: the face's v range is used, z 2 to 8\n");
    subject_extent(DL "blenddom-vnarrow.prc", &e);
    PRC_ASSERT_NEAR(e.min[2], 2.0, 1e-4);
    PRC_ASSERT_NEAR(e.max[2], 8.0, 1e-4);

    printf("  blenddom-vwide: z 0 to 10 and nothing above\n");
    subject_extent(DL "blenddom-vwide.prc", &e);
    PRC_ASSERT_NEAR(e.min[2], 0.0, 1e-4);
    PRC_ASSERT_NEAR(e.max[2], 10.0, 1e-4);

    /* A full turn would reach y of -2 */
    printf("  blenddom-uhalf: the face's u range is used, half the cylinder\n");
    subject_extent(DL "blenddom-uhalf.prc", &e);
    PRC_ASSERT(e.min[1] > -1e-4);
    PRC_ASSERT(e.max[1] > 1.9 && e.max[1] < 2.01);
    PRC_ASSERT(e.min[0] > -2.01 && e.min[0] < -1.9 && e.max[0] > 1.9 && e.max[0] < 2.01);

    printf("  blenddom-unit: a band, z 0 to 1\n");
    subject_extent(DL "blenddom-unit.prc", &e);
    PRC_ASSERT_NEAR(e.min[2], 0.0, 1e-4);
    PRC_ASSERT_NEAR(e.max[2], 1.0, 1e-4);

    /* The origin curve held at z 5 while the line goes on: the sections lean, reaching 2 v - 5, about 15 */
    printf("  blenddom-r2-oshort: the cylinder to z 5, then sections leaning up to about z 15\n");
    subject_extent(DL "blenddom-r2-oshort.prc", &e);
    PRC_ASSERT_NEAR(e.min[2], 0.0, 1e-4);
    PRC_ASSERT(e.max[2] > 14.0 && e.max[2] < 15.001);

    /* The centre line held at z 5: one side of the sheet rises to z 10; the other falls inside the cylinder */
    printf("  blenddom-r2-cshort: an open rim at z 5, a sheet leaning up to about z 10\n");
    subject_extent(DL "blenddom-r2-cshort.prc", &e);
    PRC_ASSERT(e.min[2] > -0.001 && e.min[2] < 0.5);
    PRC_ASSERT(e.max[2] > 9.5 && e.max[2] < 10.001);

    printf("  blenddom-r2-tannull and -tanref0: the same surface\n");
    subject_extent(DL "blenddom-r2-tannull.prc", &e);
    subject_extent(DL "blenddom-r2-tanref0.prc", &t);
    PRC_ASSERT_NEAR(e.min[2], t.min[2], 1e-9);
    PRC_ASSERT_NEAR(e.max[2], t.max[2], 1e-9);
    PRC_ASSERT_NEAR(e.max_radius, t.max_radius, 1e-9);
    PRC_ASSERT(e.min[2] > -1.8 && e.min[2] < -1.6 && e.max[2] > 11.4 && e.max[2] < 11.6);

    PRC_TEST_END;
}
