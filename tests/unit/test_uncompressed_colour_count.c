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

/* The number of vertex colours of an uncompressed face is worked out from the counts in the face's
   triangulated data, and an array of four floats for each is made.

   The sum of the counts, times three corners, was kept in 32 bits, and the size of the array was that times four
   times the size of a float, so a sum that was large enough made the number of bytes wrap to a small one while
   the number of colours stayed large: the colours were then decoded into an array that was much too small.
   Such a face is refused now, as a parse error, before the array is made.

   The writer cannot make such a face, so the test writes one triangle with a colour at each corner, opens it, and
   then, in memory, gives the face the triangulated data { 1, 0x6AAAAAAA }: one triangle, as written, and a second
   count that makes the sum of the counts, times three, come to 0x40000001 once it has wrapped in 32 bits (and to
   more than 5 billion without wrapping). The face is read once as written, which must work and give the three
   colours, and once changed, which must be refused. The original data is put back before it is released. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_api.h"

#define TEST_UCC_FILENAME "test_uncompressed_colour_count_tmp.prc"

static const double tri_positions[3 * 3] = {
    0.0, 0.0, 0.0,
    1.0, 0.0, 0.0,
    0.0, 1.0, 0.0
};
static const uint32_t tri_indices[3] = { 0, 1, 2 };
static const uint32_t tri_face_counts[1] = { 1 };
static const uint8_t red_bytes[3 * 3] = { 255, 0, 0,   255, 0, 0,   255, 0, 0 };

/* Reads the first face of the file's one tessellation, and returns the code of prc_api_get_tessellation_vertices.
   The caller releases what is returned in *tree_out and *tess_out with release_all. */
static int
read_face(prc_context *ctx, prc_api_data data, prc_api_product **tree_out, prc_api_tess **tess_out,
    uint32_t *num_vertices, float *first_red)
{
    prc_api_product *tree = NULL;
    prc_api_tess *tess = NULL;
    uint32_t np = 0, npr = 0, nm = 0, nt = 0, nl = 0, ne = 0;
    uint8_t has_lines = 0;
    int code;

    PRC_ASSERT_EQ(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm), 0);
    PRC_ASSERT_EQ(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm), 0);
    PRC_ASSERT_EQ(prc_api_get_number_tessellations(ctx, data, tree, &nt, &nl, &ne, 0), 0);
    PRC_ASSERT_EQ(nt, 1u);
    tess = (prc_api_tess *)calloc(1, sizeof(prc_api_tess));
    PRC_ASSERT_NOT_NULL(tess);
    tess->num_faces = prc_api_get_number_faces(ctx, data, 0);
    PRC_ASSERT_EQ(tess->num_faces, 1u);
    tess->tess_faces = (prc_api_face *)calloc(1, sizeof(prc_api_face));
    PRC_ASSERT_NOT_NULL(tess->tess_faces);
    PRC_ASSERT_EQ(prc_api_initialize_tessellation(ctx, data, tree, 0, tess, NULL, &has_lines), 0);

    code = prc_api_get_tessellation_vertices(ctx, data, 0, 0, &tess->tess_faces[0], tess);
    *num_vertices = (uint32_t)tess->tess_faces[0].face_vertices.num_vertices;
    *first_red = code == 0 && *num_vertices > 0 ? (float)tess->tess_faces[0].face_vertices.vertices[0].color[0] : 0.0f;
    *tree_out = tree;
    *tess_out = tess;
    return code;
}

static void
release_all(prc_context *ctx, prc_api_data data, prc_api_product *tree, prc_api_tess *tess)
{
    prc_api_release_data(ctx, data, tess, 1, NULL, 0, NULL, 0, tree);
    free(tess->tess_faces);
    free(tess);
}

int
main(void)
{
    prc_context *ctx;
    prc_api_write_tessellation tess_w;
    prc_api_write_rep_item item;
    prc_api_write_node leaf, root;
    prc_api_write_node *kids[1];
    uint8_t *buf = NULL;
    size_t buf_size = 0;
    FILE *fid;
    prc_api_data data;
    prc_data *pd;
    prc_tess_3d *t3;
    prc_tess_face *face;
    uint32_t *saved_td;
    prc_unsigned_int saved_size;
    static uint32_t changed_td[2] = { 1u, 0x6AAAAAAAu };
    prc_api_product *tree = NULL;
    prc_api_tess *tess = NULL;
    uint32_t nv = 0;
    float red = 0.0f;
    int code;

    PRC_TEST_BEGIN("test_uncompressed_colour_count");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(&tess_w, 0, sizeof(tess_w));
    tess_w.kind = PRC_API_WRITE_TESS_KIND_TRIANGLES;
    tess_w.positions = tri_positions;
    tess_w.num_positions = 3;
    tess_w.tri_indices = tri_indices;
    tess_w.num_triangles = 1;
    tess_w.face_tri_counts = tri_face_counts;
    tess_w.num_faces = 1;
    tess_w.must_calculate_normals = 1;
    tess_w.vertex_colors = red_bytes;
    tess_w.num_vertex_colors = 3;

    memset(&item, 0, sizeof(item));
    item.kind = PRC_API_WRITE_RI_SURFACE;
    item.biased_tessellation_index = 1;
    memset(&leaf, 0, sizeof(leaf));
    leaf.rep_items = &item;
    leaf.num_rep_items = 1;
    leaf.name = "coloured";
    leaf.bbox_max[0] = leaf.bbox_max[1] = 1.0;
    kids[0] = &leaf;
    memset(&root, 0, sizeof(root));
    root.name = "root";
    root.children = kids;
    root.num_children = 1;
    root.bbox_max[0] = root.bbox_max[1] = 1.0;

    PRC_ASSERT_EQ(prc_api_write_prc_buffer(ctx, "uncompressed_colour_count", &root, &tess_w, 1, &buf, &buf_size), 0);
    fid = fopen(TEST_UCC_FILENAME, "wb");
    PRC_ASSERT_NOT_NULL(fid);
    PRC_ASSERT_EQ(fwrite(buf, 1, buf_size, fid), buf_size);
    fclose(fid);
    prc_api_write_prc_buffer_free(ctx, buf);

    printf("  sub-case: the face as written is read, with its colours\n");
    data = prc_api_open_contents(ctx, TEST_UCC_FILENAME);
    if (data == NULL)
        prc_api_print_error_stack(ctx);
    PRC_ASSERT_NOT_NULL(data);
    pd = (prc_data *)data;
    PRC_ASSERT_EQ(pd->file_struct[0].tessellation->tess[0].tess_type, PRC_TYPE_TESS_3D);
    t3 = pd->file_struct[0].tessellation->tess[0].tess_3d;
    face = &t3->face_tessellation_data[0];
    PRC_ASSERT(face->has_vertex_colors);
    PRC_ASSERT_EQ(face->size_of_triangulateddata, 1u);
    PRC_ASSERT_EQ(face->triangulateddata[0], 1u);
    code = read_face(ctx, data, &tree, &tess, &nv, &red);
    if (code < 0)
        prc_api_print_error_stack(ctx);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_EQ(nv, 3u);
    PRC_ASSERT_NEAR(red, 1.0, 1e-6);
    release_all(ctx, data, tree, tess);

    printf("  sub-case: counts whose sum, times three and times four, would wrap are refused\n");
    data = prc_api_open_contents(ctx, TEST_UCC_FILENAME);
    PRC_ASSERT_NOT_NULL(data);
    pd = (prc_data *)data;
    t3 = pd->file_struct[0].tessellation->tess[0].tess_3d;
    face = &t3->face_tessellation_data[0];
    saved_td = face->triangulateddata;
    saved_size = face->size_of_triangulateddata;
    face->triangulateddata = changed_td;
    face->size_of_triangulateddata = 2;

    code = read_face(ctx, data, &tree, &tess, &nv, &red);
    PRC_ASSERT_EQ(code, PRC_API_ERROR_PARSER);

    face->triangulateddata = saved_td;
    face->size_of_triangulateddata = saved_size;
    release_all(ctx, data, tree, tess);

    prc_api_release_context(ctx);
    remove(TEST_UCC_FILENAME);

    PRC_TEST_END;
}
