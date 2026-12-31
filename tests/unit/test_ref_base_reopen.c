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

/* While a file is read, the context keeps a list of the reference bases it meets, and the entity references of
   the product tree are matched against that list. The list holds pointers into the data of the file, which
   are freed with it. It was emptied only when the context was made, so a second file read on the same context
   was added after the first file's pointers, which by then pointed at freed memory, and a match was searched
   through them.

   The test writes an ordinary small model, opens it, counts what the context lists, releases the data, and
   opens the same bytes again on the same context. The second list must be the length of the first and not
   the two together.

   Before the change the second count was twice the first. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"

static const double tri_positions[3 * 3] = {
    0.0, 0.0, 0.0,
    1.0, 0.0, 0.0,
    0.0, 1.0, 0.0
};
static const uint32_t tri_indices[3] = { 0, 1, 2 };
static const uint32_t tri_face_counts[1] = { 1 };

static void
write_model(prc_context *ctx, uint8_t **buf, size_t *buf_size)
{
    prc_api_write_tessellation tess;
    prc_api_write_rep_item item;
    prc_api_write_node leaf, root;
    prc_api_write_node *kids[1];

    memset(&tess, 0, sizeof(tess));
    tess.kind = PRC_API_WRITE_TESS_KIND_TRIANGLES;
    tess.positions = tri_positions;
    tess.num_positions = 3;
    tess.tri_indices = tri_indices;
    tess.num_triangles = 1;
    tess.face_tri_counts = tri_face_counts;
    tess.num_faces = 1;
    tess.must_calculate_normals = 1;

    memset(&item, 0, sizeof(item));
    item.kind = PRC_API_WRITE_RI_SURFACE;
    item.biased_tessellation_index = 1;

    memset(&leaf, 0, sizeof(leaf));
    leaf.rep_items = &item;
    leaf.num_rep_items = 1;
    leaf.name = "leaf";
    leaf.bbox_max[0] = leaf.bbox_max[1] = 1.0;

    kids[0] = &leaf;
    memset(&root, 0, sizeof(root));
    root.name = "root";
    root.children = kids;
    root.num_children = 1;
    root.bbox_max[0] = root.bbox_max[1] = 1.0;

    PRC_ASSERT_EQ(prc_api_write_prc_buffer(ctx, "ref_base_reopen", &root, &tess, 1, buf, buf_size), 0);
    PRC_ASSERT_NOT_NULL(*buf);
}

int
main(void)
{
    prc_context *ctx;
    prc_api_data data;
    uint8_t *buf = NULL;
    size_t buf_size = 0;
    uint32_t first, second;

    PRC_TEST_BEGIN("test_ref_base_reopen");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);
    write_model(ctx, &buf, &buf_size);

    data = prc_api_open_buffer(ctx, buf, buf_size);
    PRC_ASSERT_NOT_NULL(data);
    first = ctx->graphics_content.ref_base_count;
    printf("  first open: %u reference bases listed\n", first);
    PRC_ASSERT(first > 0);
    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);

    data = prc_api_open_buffer(ctx, buf, buf_size);
    PRC_ASSERT_NOT_NULL(data);
    second = ctx->graphics_content.ref_base_count;
    printf("  second open on the same context: %u listed\n", second);
    PRC_ASSERT_EQ(second, first);
    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);

    prc_api_write_prc_buffer_free(ctx, buf);
    prc_api_release_context(ctx);

    PRC_TEST_END;
}
