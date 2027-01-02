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

/* prc_api_prep_model_tree adds up the parts, products and markups of the model into three uint32_t counts,
   and the arrays of the tree are sized from them. The pass adds a product occurrence's markups again for
   every route that reaches it, so on a file that fans out the sum can pass the largest uint32_t and wrap,
   and the arrays would then be sized short of what is needed.

   The test does not build a file that does this. It writes an ordinary small model (a root holding one leaf
   with one surface), opens it, and changes the markup count of the parsed root and leaf to the largest
   value, so that the two add up to more than a uint32_t holds. Counting must be refused; with the data put
   back it must count as before. The arrays behind those counts are never read by the counting pass, and
   the data is put back before it is released.

   Before the change the sum wrapped and the count went on without a sign of it. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_data.h"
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

    PRC_ASSERT_EQ(prc_api_write_prc_buffer(ctx, "count_wrap", &root, &tess, 1, buf, buf_size), 0);
    PRC_ASSERT_NOT_NULL(*buf);
}

int
main(void)
{
    prc_context *ctx;
    prc_api_data data;
    prc_data *pd;
    prc_asm_file_structure_tree *tree;
    prc_asm_product_occurrence *root, *leaf;
    uint8_t *buf = NULL;
    size_t buf_size = 0;
    uint32_t num_parts = 0, num_products = 0, num_markups = 0;
    uint32_t root_index = 0, leaf_index = 0, k;
    uint32_t saved_root, saved_leaf;
    uint32_t good_parts, good_products, good_markups;

    PRC_TEST_BEGIN("test_api_count_wrap");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);
    write_model(ctx, &buf, &buf_size);
    data = prc_api_open_buffer(ctx, buf, buf_size);
    PRC_ASSERT_NOT_NULL(data);
    pd = (prc_data *)data;
    tree = pd->file_struct[pd->file_structure_count - 1].tree;
    PRC_ASSERT_NOT_NULL(tree);

    /* The root is the product occurrence that has a child; the leaf is that child. */
    for (k = 0; k < tree->product_count; k++)
    {
        if (tree->products[k].references_product_occurrence.number_of_child_product_occurrences > 0)
        {
            root_index = k;
            break;
        }
    }
    PRC_ASSERT(k < tree->product_count);
    leaf_index = tree->products[root_index].references_product_occurrence.index_child_occurrence[0];
    PRC_ASSERT(leaf_index < tree->product_count);
    root = &tree->products[root_index];
    leaf = &tree->products[leaf_index];

    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &good_parts, &good_products, &good_markups) >= 0);
    printf("  counted as written: %u parts, %u products, %u markups\n", good_parts, good_products, good_markups);

    printf("  sub-case: markup counts that add up past a uint32_t are refused\n");
    saved_root = root->markups.number_of_markups;
    saved_leaf = leaf->markups.number_of_markups;
    root->markups.number_of_markups = 0xFFFFFFFFu;
    leaf->markups.number_of_markups = 0xFFFFFFFFu;
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &num_parts, &num_products, &num_markups) < 0);
    root->markups.number_of_markups = saved_root;
    leaf->markups.number_of_markups = saved_leaf;

    printf("  sub-case: with the data put back, the same counts as before\n");
    num_parts = num_products = num_markups = 0;
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &num_parts, &num_products, &num_markups) >= 0);
    PRC_ASSERT_EQ(num_parts, good_parts);
    PRC_ASSERT_EQ(num_products, good_products);
    PRC_ASSERT_EQ(num_markups, good_markups);

    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);
    prc_api_write_prc_buffer_free(ctx, buf);
    prc_api_release_context(ctx);

    PRC_TEST_END;
}
