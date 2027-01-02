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


/* Reading a wire tessellation into line primitives: two things in that code that went wrong.

   An element that is flagged as continuing from the one before it is joined to it by a line of its own, made
   from the last index of the element before. For the first element there is no element before: the code read
   the element at index -1, and the number of indices and the indices of whatever was in front of the array. The
   first element has no line to join to, and is read as the line it is.

   The array of vertex colours is freed once the colours are given to the vertices, and was freed again at the
   end of the function if the array of line primitives could not be allocated, which came next. The pointer is
   cleared when it is freed.

   The writer does not make either, so the test writes a wire of two elements that each have a colour for each
   vertex, opens it, and changes the parsed wire in memory:

     the first element is flagged as continuous, and the array of elements is given
     with an element in front of it that holds a count and no indices (which is what the old code would have read);

     the request for the array of line primitives fails.

   The original data is put back before it is released. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_internal_api.h"
#include "prc_api.h"

#define TEST_WPB_FILENAME "test_wire_primitive_block_tmp.prc"

static const float wire_positions[4 * 3] = { 0, 0, 0,  1, 0, 0,  1, 1, 0,  0, 1, 0 };
static const float wire_colors[4 * 4] = { 1, 0, 0, 1,  1, 0, 0, 1,  0, 1, 0, 1,  0, 1, 0, 1 };

static size_t fail_size = 0;
static int fail_armed = 0;

static void *
hook_malloc(void *opaque, size_t size)
{
    (void)opaque;
    if (fail_armed && size >= fail_size && size < fail_size + 256)
    {
        fail_armed = 0;
        return NULL;
    }
    return malloc(size);
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    (void)opaque;
    return realloc(ptr, size);
}

static void
hook_free(void *opaque, void *ptr)
{
    (void)opaque;
    free(ptr);
}

static void
write_file(prc_context *ctx)
{
    prc_api_write_tessellation tess_w;
    prc_api_write_wire_element wire[2];
    prc_api_write_rep_item item;
    prc_api_write_node leaf, root;
    prc_api_write_node *kids[1];
    uint8_t *buf = NULL;
    size_t buf_size = 0;
    FILE *fid;

    memset(wire, 0, sizeof(wire));
    wire[0].positions = &wire_positions[0];
    wire[0].num_vertices = 2;
    wire[0].colors = &wire_colors[0];
    wire[1].positions = &wire_positions[6];
    wire[1].num_vertices = 2;
    wire[1].colors = &wire_colors[8];
    memset(&tess_w, 0, sizeof(tess_w));
    tess_w.kind = PRC_API_WRITE_TESS_KIND_WIRE;
    tess_w.wire_elements = wire;
    tess_w.num_wire_elements = 2;

    memset(&item, 0, sizeof(item));
    item.kind = PRC_API_WRITE_RI_WIRE;
    item.biased_tessellation_index = 1;
    memset(&leaf, 0, sizeof(leaf));
    leaf.rep_items = &item;
    leaf.num_rep_items = 1;
    leaf.name = "wire";
    leaf.bbox_max[0] = leaf.bbox_max[1] = leaf.bbox_max[2] = 1.0;
    kids[0] = &leaf;
    memset(&root, 0, sizeof(root));
    root.name = "root";
    root.children = kids;
    root.num_children = 1;
    root.bbox_max[0] = root.bbox_max[1] = root.bbox_max[2] = 1.0;

    PRC_ASSERT_EQ(prc_api_write_prc_buffer(ctx, "wire_primitive_block", &root, &tess_w, 1, &buf, &buf_size), 0);
    fid = fopen(TEST_WPB_FILENAME, "wb");
    PRC_ASSERT_NOT_NULL(fid);
    PRC_ASSERT_EQ(fwrite(buf, 1, buf_size, fid), buf_size);
    fclose(fid);
    prc_api_write_prc_buffer_free(ctx, buf);
}

/* Reads the wire, with fail_size set to fail the array of line primitives if want_failure is not 0. Returns the
   code of prc_api_get_tessellation_vertices. */
static int
read_wire(prc_context *ctx, int continuous_first, int want_failure, uint32_t *num_primitives)
{
    prc_api_data data;
    prc_data *pd;
    prc_tess_3d_wire *wire;
    prc_tess_3d_wire_element guarded[2];
    prc_tess_3d_wire_element *saved_elements;
    prc_unsigned_int saved_flags;
    prc_api_product *tree = NULL;
    prc_api_tess *tess;
    uint32_t np = 0, npr = 0, nm = 0, nt = 0, nl = 0, ne = 0;
    uint8_t has_lines = 0;
    int code;

    data = prc_api_open_contents(ctx, TEST_WPB_FILENAME);
    if (data == NULL)
        prc_api_print_error_stack(ctx);
    PRC_ASSERT_NOT_NULL(data);
    pd = (prc_data *)data;
    PRC_ASSERT_EQ(pd->file_struct[0].tessellation->tess[0].tess_type, PRC_TYPE_TESS_3D_Wire);
    wire = pd->file_struct[0].tessellation->tess[0].tess_3d_wire;
    PRC_ASSERT_EQ(wire->number_of_wire_elements, 2u);
    PRC_ASSERT_EQ(wire->number_of_wire_indexes, 6u);
    saved_elements = wire->wire_elements;
    saved_flags = saved_elements[0].is_connected;

    if (continuous_first)
    {
        /* One element, the first of the array, flagged as continuous, with an element in front of it */
        memset(guarded, 0, sizeof(guarded));
        guarded[0].number_of_wire_indexes = 0x10000000u;   /* what is read from in front of the array */
        guarded[1] = saved_elements[0];
        guarded[1].is_connected = saved_flags | PRC_3DWIRETESSDATA_IsContinuous;
        wire->wire_elements = &guarded[1];
        wire->number_of_wire_elements = 1;
    }

    PRC_ASSERT_EQ(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm), 0);
    PRC_ASSERT_EQ(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm), 0);
    PRC_ASSERT_EQ(prc_api_get_number_tessellations(ctx, data, tree, &nt, &nl, &ne, 0), 0);
    PRC_ASSERT_EQ(nt, 1u);
    tess = (prc_api_tess *)calloc(1, sizeof(prc_api_tess));
    PRC_ASSERT_NOT_NULL(tess);
    tess->num_faces = 0;
    tess->tess_faces = (prc_api_face *)calloc(1, sizeof(prc_api_face));
    PRC_ASSERT_NOT_NULL(tess->tess_faces);
    PRC_ASSERT_EQ(prc_api_initialize_tessellation(ctx, data, tree, 0, tess, NULL, &has_lines), 0);
    PRC_ASSERT_EQ(tess->type, PRC_API_TESS_3D_Wire);

    if (want_failure)
    {
        /* The array of line primitives has twice the wire's number of indexes, of this size each (the allocator adds a little to a request, so a request a little over is the one) */
        fail_size = 2 * (size_t)wire->number_of_wire_indexes * sizeof(prc_internal_api_wire);
        fail_armed = 1;
    }
    code = prc_api_get_tessellation_vertices(ctx, data, 0, 0, NULL, tess);
    fail_armed = 0;
    *num_primitives = (uint32_t)tess->num_line_primitives;

    if (continuous_first)
    {
        wire->wire_elements = saved_elements;
        wire->number_of_wire_elements = 2;
    }
    prc_api_release_data(ctx, data, tess, 1, NULL, 0, NULL, 0, tree);
    free(tess->tess_faces);
    free(tess);
    return code;
}

int
main(int argc, char **argv)
{
    prc_hooks hooks;
    prc_context *ctx;
    uint32_t np = 0;
    int code;

    /* A number on the command line runs only that sub-case, to see one by itself */
    PRC_TEST_BEGIN("test_wire_primitive_block");

    memset(&hooks, 0, sizeof(hooks));
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    ctx = prc_api_new_context(&hooks);
    PRC_ASSERT_NOT_NULL(ctx);
    write_file(ctx);

    printf("  sub-case: the wire as written reads, as two lines\n");
    if (argc <= 1 || atoi(argv[1]) == 0)
    {
        code = read_wire(ctx, 0, 0, &np);
        PRC_ASSERT_EQ(code, 0);
        PRC_ASSERT_EQ(np, 2u);
    }

    printf("  sub-case: a first element flagged as continuous is read as a line\n");
    if (argc <= 1 || atoi(argv[1]) == 1)
    {
        code = read_wire(ctx, 1, 0, &np);
        PRC_ASSERT_EQ(code, 0);
        PRC_ASSERT_EQ(np, 1u);
    }

    printf("  sub-case: the array of line primitives cannot be allocated, after the colours are freed\n");
    if (argc <= 1 || atoi(argv[1]) == 2)
    {
        code = read_wire(ctx, 0, 1, &np);
        PRC_ASSERT_EQ(code, PRC_API_ERROR_MEMORY);
    }

    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    remove(TEST_WPB_FILENAME);
    PRC_TEST_END;
}
