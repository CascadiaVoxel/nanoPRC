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

/* The counts in an uncompressed face's triangulated data, and the indices they lead to, are checked against the
   sizes of the arrays they are read from.

   A face's triangulated data holds a count for each kind of triangle it uses, then for fans and strips the
   number of indices of each group. The reader took each count from the next position in the data without
   looking whether the position was inside the data, and took fan and strip groups as many as the count said. It
   then read the face's indices, from its array of triangulated indices, for as many corners as the counts gave,
   without looking whether the array was that long. On a build whose size_t is 32 bits the products of a count
   with 2 or 3 could also wrap. A count or an index that is not inside its array is refused now, as a parse error.

   The writer cannot make such a face, so the test writes one triangle with no colours, opens it, and changes
   the parsed face in memory:

     as written                  must read: three corners
     a fan count past the end    the face says it has fans, but its data holds only the triangle count
     more fans than entries      the fan count is larger than the entries left
     too many triangles          a triangle count of 0x55555556 (three times it is more than 4 billion)
     a short index array         the array of triangulated indices says it has 2 words, the triangle needs 3

   The context's allocator refuses a request over 64 MB, so that a count that is not refused does not ask for
   gigabytes. The original data is put back before it is released. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_api.h"

#define TEST_UFB_FILENAME "test_uncompressed_face_bounds_tmp.prc"

static const double tri_positions[3 * 3] = {
    0.0, 0.0, 0.0,
    1.0, 0.0, 0.0,
    0.0, 1.0, 0.0
};
static const uint32_t tri_indices[3] = { 0, 1, 2 };
static const uint32_t tri_face_counts[1] = { 1 };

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


static void *
hook_malloc(void *opaque, size_t size)
{
    (void)opaque;
    if (size > 64u * 1024u * 1024u)
        return NULL;
    return malloc(size);
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    (void)opaque;
    if (size > 64u * 1024u * 1024u)
        return NULL;
    return realloc(ptr, size);
}

static void
hook_free(void *opaque, void *ptr)
{
    (void)opaque;
    free(ptr);
}

/* One sub-case: opens the file, runs change() on the parsed face, reads the face and gives the code */
typedef struct
{
    const char *label;
    uint32_t flag;                /* used_entities_flag, or 0 to leave it */
    const uint32_t *td;           /* triangulated data to give the face, or NULL to leave it */
    uint32_t td_size;
    uint32_t index_words;         /* number_of_triangulated_indicies, or 0 to leave it */
    const uint32_t *indices;      /* the array of triangulated indices to give the tessellation, or NULL to leave it */
    int want_code;
} subcase;

/* Each of these has a zero or two after the entries the face is told it has, so that a read past them reads
   something that is not the next thing in memory */
static const uint32_t td_fan_count_missing[4] = { 1u, 0u, 0u, 0u };
static const uint32_t td_fan_groups_too_many[8] = { 1u, 2u, 3u, 0u, 0u, 0u, 0u, 0u };
static const uint32_t td_triangles_too_many[2] = { 0x55555556u, 0u };
/* An array of indices all the way to position 0, long enough that a read past the fan data still finds something */
static const uint32_t long_indices[16] = { 0 };

int
main(int argc, char **argv)
{
    static const subcase cases[] = {
        { "as written", 0, NULL, 0, 0, NULL, 0 },
        { "a fan count past the end of the face's entries",
            PRC_FACETESSDATA_Triangle | PRC_FACETESSDATA_TriangleFan, td_fan_count_missing, 1, 0, NULL, PRC_API_ERROR_PARSER },
        { "more fans than there are entries left",
            PRC_FACETESSDATA_Triangle | PRC_FACETESSDATA_TriangleFan, td_fan_groups_too_many, 3, 16, long_indices, PRC_API_ERROR_PARSER },
        { "more triangles than a 64-bit count of indices can hold in the array",
            0, td_triangles_too_many, 1, 0, NULL, PRC_API_ERROR_PARSER },
        { "an index array shorter than the corners that are counted",
            0, NULL, 0, 2, NULL, PRC_API_ERROR_PARSER }
    };
    prc_hooks hooks;
    prc_context *ctx;
    prc_api_write_tessellation tess_w;
    prc_api_write_rep_item item;
    prc_api_write_node leaf, root;
    prc_api_write_node *kids[1];
    uint8_t *buf = NULL;
    size_t buf_size = 0;
    FILE *fid;
    size_t c;

    PRC_TEST_BEGIN("test_uncompressed_face_bounds");

    memset(&hooks, 0, sizeof(hooks));
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    ctx = prc_api_new_context(&hooks);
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

    memset(&item, 0, sizeof(item));
    item.kind = PRC_API_WRITE_RI_SURFACE;
    item.biased_tessellation_index = 1;
    memset(&leaf, 0, sizeof(leaf));
    leaf.rep_items = &item;
    leaf.num_rep_items = 1;
    leaf.name = "triangle";
    leaf.bbox_max[0] = leaf.bbox_max[1] = 1.0;
    kids[0] = &leaf;
    memset(&root, 0, sizeof(root));
    root.name = "root";
    root.children = kids;
    root.num_children = 1;
    root.bbox_max[0] = root.bbox_max[1] = 1.0;

    PRC_ASSERT_EQ(prc_api_write_prc_buffer(ctx, "uncompressed_face_bounds", &root, &tess_w, 1, &buf, &buf_size), 0);
    fid = fopen(TEST_UFB_FILENAME, "wb");
    PRC_ASSERT_NOT_NULL(fid);
    PRC_ASSERT_EQ(fwrite(buf, 1, buf_size, fid), buf_size);
    fclose(fid);
    prc_api_write_prc_buffer_free(ctx, buf);

    for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++)
    {
        prc_api_data data;
        prc_data *pd;
        prc_tess_3d *t3;
        prc_tess_face *face;
        prc_api_product *tree = NULL;
        prc_api_tess *tess = NULL;
        uint32_t nv = 0;
        float red = 0.0f;
        int code;
        const uint32_t *saved_td;
        uint32_t *saved_indices;
        prc_unsigned_int saved_size, saved_flag, saved_words;

        /* A number on the command line runs only that sub-case, to see one by itself */
        if (argc > 1 && (size_t)atoi(argv[1]) != c)
            continue;
        printf("  sub-case: %s\n", cases[c].label);
        data = prc_api_open_contents(ctx, TEST_UFB_FILENAME);
        if (data == NULL)
            prc_api_print_error_stack(ctx);
        PRC_ASSERT_NOT_NULL(data);
        pd = (prc_data *)data;
        PRC_ASSERT_EQ(pd->file_struct[0].tessellation->tess[0].tess_type, PRC_TYPE_TESS_3D);
        t3 = pd->file_struct[0].tessellation->tess[0].tess_3d;
        face = &t3->face_tessellation_data[0];
        PRC_ASSERT_EQ(face->size_of_triangulateddata, 1u);
        PRC_ASSERT_EQ(face->triangulateddata[0], 1u);
        PRC_ASSERT_EQ(t3->number_of_triangulated_indicies, 3u);

        /* Changed in memory, and put back before the data is released */
        saved_td = face->triangulateddata;
        saved_size = face->size_of_triangulateddata;
        saved_flag = face->used_entities_flag;
        saved_words = t3->number_of_triangulated_indicies;
        saved_indices = t3->triangulated_index_array;
        if (cases[c].flag != 0)
            face->used_entities_flag = cases[c].flag;
        if (cases[c].td != NULL)
        {
            face->triangulateddata = (uint32_t *)cases[c].td;
            face->size_of_triangulateddata = cases[c].td_size;
        }
        if (cases[c].indices != NULL)
            t3->triangulated_index_array = (uint32_t *)cases[c].indices;
        if (cases[c].index_words != 0)
            t3->number_of_triangulated_indicies = cases[c].index_words;

        code = read_face(ctx, data, &tree, &tess, &nv, &red);
        PRC_ASSERT_EQ(code, cases[c].want_code);
        if (cases[c].want_code == 0)
            PRC_ASSERT_EQ(nv, 3u);

        face->triangulateddata = (uint32_t *)saved_td;
        face->size_of_triangulateddata = saved_size;
        face->used_entities_flag = saved_flag;
        t3->number_of_triangulated_indicies = saved_words;
        t3->triangulated_index_array = saved_indices;
        release_all(ctx, data, tree, tess);
    }

    prc_api_release_context(ctx);
    remove(TEST_UFB_FILENAME);

    PRC_TEST_END;
}
