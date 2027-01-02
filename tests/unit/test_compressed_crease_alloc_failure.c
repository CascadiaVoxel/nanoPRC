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

/* Rebuilding the normals of a compressed tessellation must leave the structure releasable when an allocation
   fails.

   prc_compressed_tess_apply_crease_angle frees the old normal arrays and then allocates the new ones. The
   allocation that failed left the old pointers in the structure, pointing at memory already freed, and the
   function returned an error; releasing the structure then freed the same memory a second time.

   The test fails each allocation of the call in turn, one run per allocation, on an octahedron written by
   nanoPRC's own encoder without normals, so that the decoder has to rebuild them, and releases the structure after each. Run to the end, the call allocates and the
   structure is whole. */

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

/* An allocator that fails the Nth allocation made after it is armed */
typedef struct
{
    long armed;     /* 0 = never fail */
    long count;
    int failed;
} fail_state;

static int
should_fail(fail_state *st)
{
    if (st->armed == 0)
        return 0;
    st->count++;
    if (st->count == st->armed)
    {
        st->failed = 1;
        return 1;
    }
    return 0;
}

static void *
hook_malloc(void *opaque, size_t size)
{
    return should_fail((fail_state *)opaque) ? NULL : malloc(size);
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    return should_fail((fail_state *)opaque) ? NULL : realloc(ptr, size);
}

static void
hook_free(void *opaque, void *ptr)
{
    (void)opaque;
    free(ptr);
}

static void
test_fail_each_allocation(void)
{
    fail_state st;
    prc_hooks hooks;
    prc_context *ctx;
    double positions[6 * 3];
    uint32_t tris[8 * 3];
    uint32_t x, t, c;
    long k, finished_at = 0;
    long failures_seen = 0;

    for (x = 0; x < 6; x++)
    {
        memcpy(&positions[x * 3], OCT_POS[x], sizeof(OCT_POS[x]));
    }
    for (t = 0; t < 8; t++)
        for (c = 0; c < 3; c++)
            tris[t * 3 + c] = OCT_TRIS[t][c];

    memset(&st, 0, sizeof(st));
    hooks.opaque = &st;
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    ctx = prc_new_context(&hooks);
    PRC_ASSERT_NOT_NULL(ctx);

    for (k = 1; k < 200 && finished_at == 0; k++)
    {
        prc_tess_3d_compressed *parsed = NULL;
        prc_bit_write_state w;
        prc_bit_state r;
        int code;

        st.armed = 0;
        PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 256), 0);
        PRC_ASSERT_EQ(prc_write_compress_tess_entry(ctx, &w, positions, 6, NULL, 0, tris, tris, 8,
            NULL, 0, NULL, 0, NULL, NULL, 0, 0, prc_write_tol_absolute(1e-4), 30.0), 0);
        PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);
        prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
        PRC_ASSERT_EQ(prc_parse_tess_3d_compressed(ctx, &r, &parsed, 0), 0);
        PRC_ASSERT_NOT_NULL(parsed);
        PRC_ASSERT(parsed->must_recalculate_normals);

        /* Parsing has already rebuilt the normals once. Decode again, which leaves one normal for each
           triangle, as the function expects to find them */
        free_decoded(ctx, parsed);
        PRC_ASSERT_EQ(prc_decode_compressed_tess(ctx, parsed, 0), 0);

        /* Fail the k-th allocation of this call */
        st.count = 0;
        st.failed = 0;
        st.armed = k;
        code = prc_compressed_tess_apply_crease_angle(ctx, parsed);
        st.armed = 0;
        if (st.failed)
        {
            PRC_ASSERT(code < 0);
            failures_seen++;
        }
        else
        {
            PRC_ASSERT_EQ(code, 0);
            finished_at = k;
        }

        /* A double free here ends the run */
        free_parsed(ctx, parsed);
        prc_bitwrite_release(ctx, &w);
    }

    printf("  the call allocates %ld times; each of the %ld was failed in turn and the structure released\n",
        finished_at - 1, failures_seen);
    PRC_ASSERT(finished_at > 1);
    PRC_ASSERT_EQ(failures_seen, finished_at - 1);
    prc_release_context(ctx);
}

int
main(void)
{
    PRC_TEST_BEGIN("compressed tessellation, normals rebuilt when an allocation fails");

    test_fail_each_allocation();

    PRC_TEST_END;
}
