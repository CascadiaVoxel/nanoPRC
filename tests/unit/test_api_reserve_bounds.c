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

/* prc_api_create_model_tree builds the tree into three arrays (parts, products, markups) sized from the
   counts that prc_api_prep_model_tree gives it. The two work out what is needed by different rules, so the
   second pass must not take more than the first counted. It used to write past the end of an array when it
   needed more.

   The test does not build a file on which the two passes disagree. It writes an ordinary small model (a root
   holding one leaf with one surface), reads the counts the first pass gives, and then hands the second pass one
   less than it needs of products, and then of parts. Both must be refused, and the full counts must still build.

   Before the change the short array was written past its end. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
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

    PRC_ASSERT_EQ(prc_api_write_prc_buffer(ctx, "reserve_bounds", &root, &tess, 1, buf, buf_size), 0);
    PRC_ASSERT_NOT_NULL(*buf);
}

int
main(void)
{
    prc_context *ctx;
    prc_api_data data;
    prc_api_product *tree = NULL;
    uint8_t *buf = NULL;
    size_t buf_size = 0;
    uint32_t num_parts = 0, num_products = 0, num_markups = 0;

    PRC_TEST_BEGIN("test_api_reserve_bounds");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);
    write_model(ctx, &buf, &buf_size);
    data = prc_api_open_buffer(ctx, buf, buf_size);
    PRC_ASSERT_NOT_NULL(data);

    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &num_parts, &num_products, &num_markups) >= 0);
    printf("  counted: %u parts, %u products, %u markups\n", num_parts, num_products, num_markups);
    PRC_ASSERT(num_parts >= 1);
    PRC_ASSERT(num_products >= 2);

    printf("  sub-case: one product fewer than counted is refused\n");
    tree = NULL;
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, num_parts, num_products - 1, num_markups) < 0);

    printf("  sub-case: one part fewer than counted is refused\n");
    tree = NULL;
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, num_parts - 1, num_products, num_markups) < 0);

    printf("  sub-case: the counts as given build the tree\n");
    tree = NULL;
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, num_parts, num_products, num_markups) >= 0);
    PRC_ASSERT_NOT_NULL(tree);

    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, tree);
    prc_api_write_prc_buffer_free(ctx, buf);
    prc_api_release_context(ctx);

    PRC_TEST_END;
}
