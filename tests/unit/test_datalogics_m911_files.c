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


/* A curve moved by a 3D Linear function (PRC_TYPE_MATH_FCT_3D_Linear, type 911): the Datalogics m911 files of
   22 December 2026 (tests/fixtures/datalogics, with m911-README.md).

   Each file holds one circle of radius 15 in the XY plane, centred on the origin. In four of them the circle is the
   base curve of a PRC_TYPE_CRV_Transform whose function is a 3D Linear function. The README gives what Adobe Acrobat
   draws (the stored nine numbers are read by column, x' = m0 x + m3 y + m6 z + vect[0]):

   - m911-circle and m911-identity: the flat circle;
   - m911-R, stored 1 0 0, 0 1 0, 0.5 0 0: still flat;
   - m911-C, stored 1 0 0.5, 0 1 0, 0 0 1: tilted, z = 0.5 x;
   - m911-vect, the identity with vect = (0, 0, 10): lifted to z = 10.

   A transformed curve used to stop the whole file with "Unsupported curve type 26". This reads each file's wire and
   checks the points against that. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"

#ifndef PRC_TEST_FIXTURES_DIR
#define PRC_TEST_FIXTURES_DIR "tests/fixtures"
#endif
#define DL PRC_TEST_FIXTURES_DIR "/datalogics/"

typedef struct
{
    uint32_t count;
    double x_min, x_max;
    double max_z_error_flat;   /* largest |z| */
    double max_z_error_tilted; /* largest |z - 0.5 x| */
    double max_z_error_lifted; /* largest |z - 10| */
} wire_found;

static void
read_wire(const char *file, wire_found *out)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_api_data data;
    prc_api_product *tree = NULL;
    prc_api_tess tess;
    uint32_t np = 0, npr = 0, nm = 0, nt = 0, nl = 0, nx = 0, v, n = 0;
    prc_api_vertex *vs = NULL;
    char path[1024];

    memset(out, 0, sizeof(*out));
    memset(&tess, 0, sizeof(tess));
    out->x_min = 1e30;
    out->x_max = -1e30;
    PRC_ASSERT_NOT_NULL(ctx);
    snprintf(path, sizeof(path), "%s%s", DL, file);
    data = prc_api_open_contents(ctx, path);
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm) >= 0);
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm) >= 0);
    if (prc_api_get_number_tessellations(ctx, data, tree, &nt, &nl, &nx, 0) < 0)
        prc_api_print_error_stack(ctx);
    PRC_ASSERT_EQ(nx, 1);
    PRC_ASSERT_EQ(prc_api_get_number_exact_geom_objects(ctx, data), 1);
    tess.num_shells = prc_api_get_number_exact_geom_shells(ctx, data, 0);
    PRC_ASSERT_EQ(tess.num_shells, 1);
    tess.shells = (prc_api_shell *)calloc(1, sizeof(prc_api_shell));
    PRC_ASSERT_NOT_NULL(tess.shells);
    tess.shells[0].num_faces = prc_api_get_number_exact_geom_faces(ctx, data, 0, 0);
    PRC_ASSERT_EQ(tess.shells[0].num_faces, 1);
    tess.shells[0].shell_faces = (prc_api_face *)calloc(1, sizeof(prc_api_face));
    PRC_ASSERT_NOT_NULL(tess.shells[0].shell_faces);
    PRC_ASSERT(prc_api_get_exact_geometry_tessellation_vertices(ctx, data, tree, 0, 0, 0, 0, &tess) >= 0);
    PRC_ASSERT(tess.shells[0].shell_faces[0].is_exact_geom_wire);
    PRC_ASSERT_EQ(prc_api_get_face_vertices(ctx, &tess, 0, &n, &vs), 0);
    PRC_ASSERT_NOT_NULL(vs);
    PRC_ASSERT(n >= 16);
    out->count = n;
    for (v = 0; v < n; v++)
    {
        double x = vs[v].position[0], z = vs[v].position[2];

        if (x < out->x_min) out->x_min = x;
        if (x > out->x_max) out->x_max = x;
        if (fabs(z) > out->max_z_error_flat) out->max_z_error_flat = fabs(z);
        if (fabs(z - 0.5 * x) > out->max_z_error_tilted) out->max_z_error_tilted = fabs(z - 0.5 * x);
        if (fabs(z - 10.0) > out->max_z_error_lifted) out->max_z_error_lifted = fabs(z - 10.0);
    }
    /* the process ends here; the context and the tessellation are not released one by one */
}

int
main(void)
{
    wire_found f;
    const char *flat[] = { "m911-circle.prc", "m911-identity.prc", "m911-R.prc" };
    size_t k;

    PRC_TEST_BEGIN("Datalogics m911 files: a curve moved by a 3D Linear function");

    for (k = 0; k < sizeof(flat) / sizeof(flat[0]); k++)
    {
        printf("  %s: the flat circle, radius 15, z = 0\n", flat[k]);
        read_wire(flat[k], &f);
        PRC_ASSERT(f.x_min < -14.5 && f.x_min > -15.0001);
        PRC_ASSERT(f.x_max > 14.5 && f.x_max < 15.0001);
        PRC_ASSERT(f.max_z_error_flat < 1e-9);
    }

    printf("  m911-C.prc: tilted, z = 0.5 x, so it reaches z = +7.5 at x = 15\n");
    read_wire("m911-C.prc", &f);
    PRC_ASSERT(f.x_max > 14.5 && f.x_max < 15.0001);
    PRC_ASSERT(f.max_z_error_tilted < 1e-9);
    PRC_ASSERT(f.max_z_error_flat > 7.0);

    printf("  m911-vect.prc: lifted to z = 10\n");
    read_wire("m911-vect.prc", &f);
    PRC_ASSERT(f.x_max > 14.5 && f.x_max < 15.0001);
    PRC_ASSERT(f.max_z_error_lifted < 1e-9);

    PRC_TEST_END;
}
