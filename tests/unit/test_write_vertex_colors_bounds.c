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


/* A face with nothing in it must be written as having no vertex colours.

   The writer takes one colour for each vertex reference of a face, in face order, from the caller's array. It wrote a
   face's first colour without asking whether the face had any, so a face with no triangles, fans or strips (the last
   face, say) read one colour past the end of the array, and wrote a colour array the reader refuses: an array of
   colours for a face that has no vertex references.

   The test writes two faces, the second empty, with exactly the three colours the first needs, and reads the result
   back. The first face must keep its three colours and the empty one must have none. (An address checker also finds
   the over-read in the unfixed writer; the read back finds it without one.) */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"
#include "prc_write_tess_3d.h"
#include "prc_parse_tess.h"

static const double positions[3 * 3] = {
    0.0, 0.0, 0.0,
    1.0, 0.0, 0.0,
    0.0, 1.0, 0.0
};
static const uint32_t tri_indices[3] = { 0, 1, 2 };
static const uint32_t face_tri_counts[2] = { 1, 0 };

static void
free_parsed(prc_context *ctx, prc_tess_3d *d)
{
    uint32_t k;

    if (d->tessellation_coordinates.coordinates != NULL)
        prc_free(ctx, d->tessellation_coordinates.coordinates);
    if (d->normal_coordinates != NULL)
        prc_free(ctx, d->normal_coordinates);
    if (d->triangulated_index_array != NULL)
        prc_free(ctx, d->triangulated_index_array);
    if (d->face_tessellation_data != NULL)
    {
        for (k = 0; k < d->number_of_face_tessellation; k++)
        {
            prc_tess_face *f = &d->face_tessellation_data[k];

            if (f->triangulateddata != NULL)
                prc_free(ctx, f->triangulateddata);
            if (f->has_vertex_colors && f->vertex_colors.color_data.remaining_vertices != NULL)
                prc_free(ctx, f->vertex_colors.color_data.remaining_vertices);
        }
        prc_free(ctx, d->face_tessellation_data);
    }
    prc_free(ctx, d);
}

int
main(void)
{
    prc_write_tess_3d_params p;
    prc_bit_write_state w;
    prc_bit_state r;
    prc_tess_3d *parsed = NULL;
    prc_context *ctx;
    uint8_t *colors;
    int code;

    PRC_TEST_BEGIN("write vertex colours, an empty face has none");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* A heap copy of exactly the bytes given, so that a read past them is a read past the allocation */
    colors = (uint8_t *)malloc(9);
    PRC_ASSERT_NOT_NULL(colors);
    memset(colors, 200, 9);

    memset(&p, 0, sizeof(p));
    p.positions = positions;
    p.num_positions = 3;
    p.tri_indices = tri_indices;
    p.num_triangles = 1;
    p.face_tri_counts = face_tri_counts;
    p.num_faces = 2;
    p.must_calculate_normals = 1;
    p.vertex_colors = colors;
    p.num_vertex_colors = 3;

    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 256), 0);
    PRC_ASSERT_EQ(prc_write_tess_3d_ex(ctx, &w, &p), 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);

    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    code = prc_parse_tess_3d(ctx, &r, &parsed);
    if (code < 0)
        prc_print_error_stack(ctx);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_NOT_NULL(parsed);
    PRC_ASSERT_EQ(parsed->number_of_face_tessellation, 2);
    PRC_ASSERT(parsed->face_tessellation_data[0].has_vertex_colors);
    PRC_ASSERT_EQ(parsed->face_tessellation_data[0].vertex_colors.color_data.number_colors, 3);
    PRC_ASSERT(!parsed->face_tessellation_data[1].has_vertex_colors);

    free_parsed(ctx, parsed);
    prc_bitwrite_release(ctx, &w);
    free(colors);
    prc_release_context(ctx);

    PRC_TEST_END;
}
