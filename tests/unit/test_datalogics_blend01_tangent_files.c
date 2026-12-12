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

/* The blendtan files made by Datalogics for the TWG on 10 December 2026 (tests/fixtures/datalogics, with their
   README), and the result that Adobe Acrobat gives for each. A Blend01 surface with a NULL tangent_curve and no
   loops: the centre curve is the line (0, 0, 0) to (0, 0, 10), v runs over [0, 1], and only the origin curve
   differs. For a missing tangent Acrobat uses the first derivative of the CENTRE curve, unitized, and uses T x R
   as it comes, about the centre curve (the README's reading (a)):

   control  origin (2, 0, 0) to (2, 0, 10): a cylinder of radius 2, z 0 to 10
   tilt     origin (2, 0, 3) to (2, 0, 13): a slanted tube, a CIRCLE of radius 2 seen from above, z -3 to 13
   skew     origin (2, 0, 0) to (2, 4, 10): a flared tube, radius 2 to 4.47, both ends LEVEL (z 0 and 10)
   twist    a cubic origin curve: a twisted strip that spans x and y -1.79 to 1.79

   The surface is tessellated into a grid, so each extent is checked with the room that a grid gives (a vertex
   falls a little short of the extreme), and against the other readings, which differ by far more. */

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
    extent e;

    PRC_TEST_BEGIN("Datalogics blendtan files: Blend01 with no tangent curve");

    /* Reading (d), the origin curve as the base point, would move the cylinder 2 along +x */
    printf("  blendtan-control: a cylinder of radius 2 on the axis, z 0 to 10\n");
    subject_extent(DL "blendtan-control.prc", &e);
    PRC_ASSERT(e.min[0] > -2.01 && e.min[0] < -1.9 && e.max[0] > 1.9 && e.max[0] < 2.01);
    PRC_ASSERT(e.min[1] > -2.01 && e.min[1] < -1.9 && e.max[1] > 1.9 && e.max[1] < 2.01);
    PRC_ASSERT_NEAR(e.min[2], 0.0, 1e-4);
    PRC_ASSERT_NEAR(e.max[2], 10.0, 1e-4);

    /* Rescaling T x R to the length of R, the readings (c) and (c'), would stretch y to 3.6 */
    printf("  blendtan-tilt: seen from above a circle of radius 2, z -3 to 13\n");
    subject_extent(DL "blendtan-tilt.prc", &e);
    PRC_ASSERT(e.min[0] > -2.01 && e.min[0] < -1.9 && e.max[0] > 1.9 && e.max[0] < 2.01);
    PRC_ASSERT(e.min[1] > -2.01 && e.min[1] < -1.9 && e.max[1] > 1.9 && e.max[1] < 2.01);
    PRC_ASSERT(e.min[2] > -3.001 && e.min[2] < -2.8);
    PRC_ASSERT(e.max[2] > 12.8 && e.max[2] < 13.001);

    /* The origin curve's derivative, the readings (b) and (c'), would tilt the ends by about 0.74 each way:
       z would run from below 0 to above 10 */
    printf("  blendtan-skew: a flared tube, radius up to 4.47, both ends level (z 0 to 10)\n");
    subject_extent(DL "blendtan-skew.prc", &e);
    PRC_ASSERT_NEAR(e.min[2], 0.0, 1e-4);
    PRC_ASSERT_NEAR(e.max[2], 10.0, 1e-4);
    PRC_ASSERT(e.max_radius > 4.3 && e.max_radius < 4.48);
    PRC_ASSERT(fabs(e.min[0] + e.max[0]) < 0.2 && fabs(e.min[1] + e.max[1]) < 0.2);

    /* Reading (c) spans -2 to 2, (c') -1.95 to 1.95, (a) -1.79 to 1.79 */
    printf("  blendtan-twist: spans x and y about -1.79 to 1.79\n");
    subject_extent(DL "blendtan-twist.prc", &e);
    PRC_ASSERT(e.min[0] > -1.80 && e.min[0] < -1.70 && e.max[0] > 1.70 && e.max[0] < 1.80);
    PRC_ASSERT(e.min[1] > -1.80 && e.min[1] < -1.70 && e.max[1] > 1.70 && e.max[1] < 1.80);

    PRC_TEST_END;
}
