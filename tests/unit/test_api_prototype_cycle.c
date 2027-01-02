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

/* prc_api_prep_model_tree counts the products, parts and markups of the model by following each product
   occurrence's prototype and children. The file names those, so it can name a product occurrence as its own
   prototype, or as the child of one of its descendants, and followed without a limit that never ends.

   The test does not build a file that does this. It writes an ordinary small model (a root holding one leaf
   with one surface), opens it, and then changes the parsed data: first the root's prototype is set to the
   root itself, then the leaf's prototype is set to the root (so root, child leaf, prototype root, and so on).
   Counting must be refused each time, and with the data put back it must count as before.

   Before the change both sub-cases looped without end; this test has a timeout so that a return of that
   shows as a failure and not a hang. */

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

    PRC_ASSERT_EQ(prc_api_write_prc_buffer(ctx, "prototype_cycle", &root, &tess, 1, buf, buf_size), 0);
    PRC_ASSERT_NOT_NULL(*buf);
}

int
main(void)
{
    prc_context *ctx;
    prc_api_data data;
    prc_data *pd;
    prc_asm_file_structure_tree *tree;
    prc_references_of_product_occurrence *root_refs, *leaf_refs;
    uint8_t *buf = NULL;
    size_t buf_size = 0;
    uint32_t num_parts = 0, num_products = 0, num_markups = 0;
    uint32_t root_index = 0, leaf_index = 0, k;
    uint32_t saved_prototype;
    prc_bool saved_flag;
    uint32_t good_parts, good_products, good_markups;

    PRC_TEST_BEGIN("test_api_prototype_cycle");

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
    root_refs = &tree->products[root_index].references_product_occurrence;
    leaf_index = root_refs->index_child_occurrence[0];
    PRC_ASSERT(leaf_index < tree->product_count);
    leaf_refs = &tree->products[leaf_index].references_product_occurrence;

    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &good_parts, &good_products, &good_markups) >= 0);
    printf("  counted as written: %u parts, %u products, %u markups\n", good_parts, good_products, good_markups);

    printf("  sub-case: a product occurrence that is its own prototype is refused\n");
    saved_prototype = root_refs->biased_index_prototype;
    saved_flag = root_refs->prototype_in_same_file_structure.flag;
    root_refs->biased_index_prototype = root_index + 1;
    root_refs->prototype_in_same_file_structure.flag = 1;
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &num_parts, &num_products, &num_markups) < 0);
    root_refs->biased_index_prototype = saved_prototype;
    root_refs->prototype_in_same_file_structure.flag = saved_flag;

    printf("  sub-case: a child whose prototype is its parent is refused\n");
    saved_prototype = leaf_refs->biased_index_prototype;
    saved_flag = leaf_refs->prototype_in_same_file_structure.flag;
    leaf_refs->biased_index_prototype = root_index + 1;
    leaf_refs->prototype_in_same_file_structure.flag = 1;
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &num_parts, &num_products, &num_markups) < 0);
    leaf_refs->biased_index_prototype = saved_prototype;
    leaf_refs->prototype_in_same_file_structure.flag = saved_flag;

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
