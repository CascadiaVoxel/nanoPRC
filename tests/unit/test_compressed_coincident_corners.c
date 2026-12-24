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

/* A compressed tessellation triangle whose corners coincide has no normal
   direction to compute, and must not cost the whole file.

   When the decoder rebuilds a stored normal it normalises the triangle's three
   edge vectors. A triangle with two corners at the same place has an edge of
   length zero, and the normalise failed. That error went all the way up and
   the whole tessellation, with every good triangle in it, was refused.

   The fixture is a unit cube written by nanoPRC's own encoder, with stored
   normals. The first triangle's second corner is then moved onto its first
   corner in the parsed data, which makes that triangle's first edge zero
   length. The decode must succeed, give the same number of triangles, and give
   a unit-length normal at every corner, including the ones of the flat triangle. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_write_compress_tess.h"
#include "prc_parse_tess.h"
#include "prc_parse_common.h"
#include "prc_decode_compressed_tess.h"

#define FREE_FIELD(ctx, f) do { if ((f) != NULL) prc_free((ctx), (f)); (f) = NULL; } while (0)

/* Frees what prc_decode_compressed_tess and edge extraction allocated, so
   the decoder can run again. */
static void
free_decoded(prc_context *ctx, prc_tess_3d_compressed *d)
{
    FREE_FIELD(ctx, d->triangle_indices_prc_compressed_3d);
    FREE_FIELD(ctx, d->normal_indices_prc_compressed_3d);
    FREE_FIELD(ctx, d->uv_indices_prc_compressed_3d);
    FREE_FIELD(ctx, d->point_colors_prc_compressed_3d);
    FREE_FIELD(ctx, d->vertices_prc_compressed_3d);
    FREE_FIELD(ctx, d->normals_prc_compressed_3d);
    FREE_FIELD(ctx, d->triangle_styles);
    FREE_FIELD(ctx, d->edge_vertices);
    FREE_FIELD(ctx, d->edge_indices);
}

/* Frees everything prc_parse_tess_3d_compressed allocated for this fixture. */
static void
free_parsed(prc_context *ctx, prc_tess_3d_compressed *d)
{
    free_decoded(ctx, d);
    FREE_FIELD(ctx, d->point_array);
    FREE_FIELD(ctx, d->edge_status_array);
    FREE_FIELD(ctx, d->triangle_face_array);
    FREE_FIELD(ctx, d->points_is_reference_array);
    FREE_FIELD(ctx, d->point_reference_array);
    FREE_FIELD(ctx, d->normal_is_reversed);
    FREE_FIELD(ctx, d->normal_binary_data);
    FREE_FIELD(ctx, d->normal_angle_array);
    FREE_FIELD(ctx, d->normal_angle_array_scaled);
    FREE_FIELD(ctx, d->is_face_planar);
    FREE_FIELD(ctx, d->is_point_color_on_face);
    FREE_FIELD(ctx, d->point_color_array);
    FREE_FIELD(ctx, d->decoded_point_color_array);
    FREE_FIELD(ctx, d->is_multiple_line_attribute_on_face);
    FREE_FIELD(ctx, d->line_attribute_array);
    FREE_FIELD(ctx, d->face_has_texture);
    FREE_FIELD(ctx, d->uv_coordinates_3d);
    prc_free(ctx, d);
}

/* Octahedron, corners on the six axis points, faces counter-clockwise seen
   from outside. Each corner's stored normal is its own position direction, so
   the normals vary across a face and the encoder has to store them. */
static const double OCT_POS[6][3] = {
    { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
};
static const uint32_t OCT_TRIS[8][3] = {
    { 0, 2, 4 }, { 2, 1, 4 }, { 1, 3, 4 }, { 3, 0, 4 },
    { 2, 0, 5 }, { 1, 2, 5 }, { 3, 1, 5 }, { 0, 3, 5 }
};

static void
test_coincident_corners(prc_context *ctx)
{
    double positions[6 * 3];
    double normals[6 * 3];
    uint32_t tris[8 * 3];
    prc_tess_3d_compressed *parsed = NULL;
    prc_bit_write_state w;
    prc_bit_state r;
    uint32_t x, n = 8, t, c, num_tris;
    int code;

    printf("  sub-case: octahedron, first triangle's second corner moved onto its first\n");
    for (x = 0; x < 6; x++)
    {
        memcpy(&positions[x * 3], OCT_POS[x], sizeof(OCT_POS[x]));
        memcpy(&normals[x * 3], OCT_POS[x], sizeof(OCT_POS[x]));
    }
    for (t = 0; t < 8; t++)
        for (c = 0; c < 3; c++)
            tris[t * 3 + c] = OCT_TRIS[t][c];

    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 256), 0);
    PRC_ASSERT_EQ(prc_write_compress_tess_entry(ctx, &w, positions, 6, normals, 6, tris, tris, n,
        NULL, 0, NULL, 0, NULL, NULL, 0, 0, prc_write_tol_absolute(1e-4), 30.0), 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);

    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    code = prc_parse_tess_3d_compressed(ctx, &r, &parsed, 0);
    if (code < 0)
        prc_print_error_stack(ctx);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_NOT_NULL(parsed);
    num_tris = parsed->triangle_face_array_size;
    PRC_ASSERT_EQ(num_tris, n);

    /* The first triangle's later corners are stored as steps from its first
       corner; a step of nothing puts corner 1 on corner 0. */
    PRC_ASSERT(parsed->point_array_size >= 3);
    parsed->point_array[3] = 0;
    parsed->point_array[4] = 0;
    parsed->point_array[5] = 0;

    /* Parsing already decoded the unmoved triangle once; drop that result. */
    free_decoded(ctx, parsed);

    code = prc_decode_compressed_tess(ctx, parsed, 0);
    if (code < 0)
        prc_print_error_stack(ctx);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_EQ(parsed->num_triangle_indices_prc_compressed_3d, num_tris * 3);
    PRC_ASSERT_NOT_NULL(parsed->normals_prc_compressed_3d);

    for (t = 0; t < (uint32_t)parsed->num_normals_prc_compressed_3d; t++)
    {
        const double *nv = &parsed->normals_prc_compressed_3d[t * 3];
        double len = sqrt(nv[0] * nv[0] + nv[1] * nv[1] + nv[2] * nv[2]);

        PRC_ASSERT(fabs(len - 1.0) < 1e-4);
    }

    free_parsed(ctx, parsed);
    prc_bitwrite_release(ctx, &w);
}

int
main(void)
{
    prc_context *ctx;

    PRC_TEST_BEGIN("compressed tessellation, coincident triangle corners");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    test_coincident_corners(ctx);

    prc_release_context(ctx);

    PRC_TEST_END;
}
