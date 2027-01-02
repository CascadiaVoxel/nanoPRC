/* Copyright (C) 2023-2027 CascadiaVoxel LLC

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


/* The degenerate-frame fallback of the compressed normals has a second form, and a decode that runs out of stored
   angles is tried again with it.

   The normals of a triangle whose frame degenerates are built on the basis of 10.3 (Basis pseudo code): trial axis
   (0,1,0), and when the first axis X is parallel to that, (1,0,0). Until 28 August 2026 nanoPRC took (0,0,1) for the
   second, and one SOLIDWORKS 2025 file (issue 486) decodes only with it. prc_vec_make_orth_basis_normals_alt is that
   older form. prc_decode_compressed_tess uses the specification's form for every file, and runs the decode a second
   time with the other only after the first failed with "More compressed normals than stored angles" and had reached
   the fallback.

   The test checks the two bases for X along y, where they differ by a quarter turn, and along x, where they agree;
   and that a tessellation that decodes the first time is decoded once, with the specification's basis. The retry
   itself is not tested: it needs a file that decodes only one way, and the reporter's file has not been received. */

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
#include "prc_vector_util.h"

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
test_bases(void)
{
    prc_basis spec, older;

    /* X along y: the second trial axis decides */
    spec.X.x = 0; spec.X.y = 1; spec.X.z = 0;
    older = spec;
    PRC_ASSERT_EQ(prc_vec_make_orth_basis_normals(&spec), 0);
    PRC_ASSERT_EQ(prc_vec_make_orth_basis_normals_alt(&older), 0);
    PRC_ASSERT_NEAR(spec.Z.x, 0.0, 1e-12);
    PRC_ASSERT_NEAR(spec.Z.y, 0.0, 1e-12);
    PRC_ASSERT_NEAR(spec.Z.z, -1.0, 1e-12);
    PRC_ASSERT_NEAR(older.Z.x, 1.0, 1e-12);
    PRC_ASSERT_NEAR(older.Z.y, 0.0, 1e-12);
    PRC_ASSERT_NEAR(older.Z.z, 0.0, 1e-12);

    /* X along x: the first trial axis works, so they agree */
    spec.X.x = 1; spec.X.y = 0; spec.X.z = 0;
    older = spec;
    PRC_ASSERT_EQ(prc_vec_make_orth_basis_normals(&spec), 0);
    PRC_ASSERT_EQ(prc_vec_make_orth_basis_normals_alt(&older), 0);
    PRC_ASSERT_NEAR(spec.Z.z, 1.0, 1e-12);
    PRC_ASSERT_NEAR(older.Z.z, 1.0, 1e-12);
    PRC_ASSERT_NEAR(spec.Y.y, older.Y.y, 1e-12);

    /* A zero vector has no basis in either */
    spec.X.x = 0; spec.X.y = 0; spec.X.z = 0;
    older = spec;
    PRC_ASSERT(prc_vec_make_orth_basis_normals(&spec) < 0);
    PRC_ASSERT(prc_vec_make_orth_basis_normals_alt(&older) < 0);
}

static void
test_first_decode_is_the_only_one(void)
{
    prc_context *ctx = prc_new_context(NULL);
    double positions[6 * 3];
    uint32_t tris[8 * 3];
    prc_bit_write_state w;
    prc_bit_state r;
    prc_tess_3d_compressed *parsed = NULL;
    uint32_t x, t, c;

    PRC_ASSERT_NOT_NULL(ctx);
    for (x = 0; x < 6; x++)
        memcpy(&positions[x * 3], OCT_POS[x], sizeof(OCT_POS[x]));
    for (t = 0; t < 8; t++)
        for (c = 0; c < 3; c++)
            tris[t * 3 + c] = OCT_TRIS[t][c];

    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 256), 0);
    PRC_ASSERT_EQ(prc_write_compress_tess_entry(ctx, &w, positions, 6, NULL, 0, tris, tris, 8,
        NULL, 0, NULL, 0, NULL, NULL, 0, 0, prc_write_tol_absolute(1e-4), 30.0), 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    PRC_ASSERT_EQ(prc_parse_tess_3d_compressed(ctx, &r, &parsed, 0), 0);
    PRC_ASSERT_NOT_NULL(parsed);

    /* Decoded the first time, with the specification's basis, and not run again */
    PRC_ASSERT_EQ(parsed->normal_basis_alt, 0);
    PRC_ASSERT_EQ(parsed->normal_angles_ran_out, 0);

    free_parsed(ctx, parsed);
    prc_bitwrite_release(ctx, &w);
    prc_release_context(ctx);
}

int
main(void)
{
    PRC_TEST_BEGIN("compressed normals, the second form of the degenerate-frame basis");
    test_bases();
    test_first_decode_is_the_only_one();
    PRC_TEST_END;
}
