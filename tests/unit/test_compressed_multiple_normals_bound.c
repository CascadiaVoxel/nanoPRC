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

/* A vertex index must be checked against the table it indexes, not only
   against the point count.

   While decoding stored normals the decoder keeps a table with an entry for
   each vertex, to know which vertices carry more than one normal. The table
   is sized from the number of triangles (three corners each). The vertex
   indices in a triangle are checked against the number of points, which the
   file states apart from the number of triangles. With more points than three
   times the triangles, an index that passed the points check could be past the
   end of the table, and the decoder read and wrote there.

   The fixture is two triangles that share no corner, written by nanoPRC's own
   encoder. In the parsed data the point count is raised to twenty, and the
   second triangle is changed to take its three corners from the reference list
   rather than from points of its own, with references to points ten to twelve.
   Those are inside the point count and outside the table, which holds six
   entries. The decode must come back with an error. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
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

/* Two triangles with no corner in common, so a second chain has to start. */
static const double POS[6][3] = {
    { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 5, 0, 0 }, { 6, 0, 0 }, { 5, 1, 0 }
};

static prc_tess_3d_compressed *
make_two_triangles(prc_context *ctx, prc_bit_write_state *w)
{
    double positions[6 * 3];
    double normals[6 * 3];
    uint32_t tris[2 * 3] = { 0, 1, 2, 3, 4, 5 };
    prc_tess_3d_compressed *parsed = NULL;
    prc_bit_state r;
    uint32_t x;
    int code;

    for (x = 0; x < 6; x++)
    {
        memcpy(&positions[x * 3], POS[x], sizeof(POS[x]));
        normals[x * 3] = 0;
        normals[x * 3 + 1] = 0;
        normals[x * 3 + 2] = 1;
    }
    if (prc_bitwrite_init(ctx, w, 256) != 0)
        return NULL;
    if (prc_write_compress_tess_entry(ctx, w, positions, 6, normals, 6, tris, tris, 2,
        NULL, 0, NULL, 0, NULL, NULL, 0, 0, prc_write_tol_absolute(1e-4), 30.0) != 0)
        return NULL;
    if (prc_bitwrite_flush(ctx, w) != 0)
        return NULL;
    prc_init_bit_state(ctx, &r, w->buf, w->byte_pos);
    code = prc_parse_tess_3d_compressed(ctx, &r, &parsed, 0);
    if (code < 0)
        prc_print_error_stack(ctx);
    return code < 0 ? NULL : parsed;
}

static void
test_reference_past_the_normals_table(prc_context *ctx)
{
    prc_bit_write_state w;
    prc_tess_3d_compressed *parsed;
    int32_t *points;
    int32_t *refs;
    int code;

    printf("  sub-case: second triangle refers to points ten to twelve, the table holds six\n");
    parsed = make_two_triangles(ctx, &w);
    PRC_ASSERT_NOT_NULL(parsed);
    PRC_ASSERT_EQ(parsed->point_array_size, 18);
    PRC_ASSERT(parsed->reference_array_size >= 6);
    PRC_ASSERT_NOT_NULL(parsed->points_is_reference_array);

    free_decoded(ctx, parsed);

    /* Twenty points: the first six as written, the rest zero. */
    points = (int32_t *)prc_calloc(ctx, 60, sizeof(int32_t));
    PRC_ASSERT_NOT_NULL(points);
    memcpy(points, parsed->point_array, 18 * sizeof(int32_t));
    prc_free(ctx, parsed->point_array);
    parsed->point_array = points;
    parsed->point_array_size = 60;

    /* The second triangle's three corners are all references. */
    parsed->points_is_reference_array[3] = 1;
    parsed->points_is_reference_array[4] = 1;
    parsed->points_is_reference_array[5] = 1;
    refs = (int32_t *)prc_calloc(ctx, 3, sizeof(int32_t));
    PRC_ASSERT_NOT_NULL(refs);
    refs[0] = 10;
    refs[1] = 11;
    refs[2] = 12;
    FREE_FIELD(ctx, parsed->point_reference_array);
    parsed->point_reference_array = refs;
    parsed->point_reference_array_size = 3;

    code = prc_decode_compressed_tess(ctx, parsed, 0);
    PRC_ASSERT(code < 0);

    free_parsed(ctx, parsed);
    prc_bitwrite_release(ctx, &w);
}

int
main(void)
{
    prc_context *ctx;

    PRC_TEST_BEGIN("compressed tessellation, vertex index against the normals table");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    test_reference_past_the_normals_table(ctx);

    prc_release_context(ctx);

    PRC_TEST_END;
}
