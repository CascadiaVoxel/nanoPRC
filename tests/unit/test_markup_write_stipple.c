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
/* Writing a line stipple (PRC_API_WRITE_MARKUP_STROKE with has_line_stipple), and reading it back as the reader
   draws it (the inverse of prc_decode_markup_tess.c, in the form Adobe Acrobat draws: Datalogics' mkpstip files).
   Four strokes, all with no block:

     0  a closed square, red, stipple lengths 2,1   -> 4 segments of 29 dashes (116)
     1  a diagonal, the same stipple                -> shares the start with the square (29)
     2  an open line, no stipple                    -> solid, and read correctly after the stipple ended
     3  an open line of 2 segments, stipple 4,1,1,1 -> 29 repeats of two dashes on each segment (116)
     4  an open line of 2 segments, stipple NULL, 0 -> Acrobat's own equal dash and gap (58)

   The file then holds two line patterns, not three: strokes 0 and 1 name the same one. Refusals are checked too. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_context.h"
#include "prc_data.h"

static const char *TEST_FILENAME = "test_markup_write_stipple.prc";

static prc_api_write_tessellation
markup_tess(prc_api_write_markup_element *el, uint32_t n)
{
    prc_api_write_tessellation t;

    memset(&t, 0, sizeof(t));
    t.kind = PRC_API_WRITE_TESS_KIND_MARKUP;
    t.markup_elements = el;
    t.num_markup_elements = n;
    return t;
}

/* Writes a part with one markup holding `el`, and returns the code of the write */
static int
write_with(prc_context *ctx, prc_api_write_markup_element *el, uint32_t n, uint8_t **buf, size_t *size)
{
    static const double part_positions[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    static const uint32_t part_tri_indices[3] = { 0, 1, 2 };
    uint32_t face_count = 1;
    prc_api_write_tessellation tess[2];
    prc_api_write_rep_item ri;
    prc_api_write_markup markup;
    prc_api_write_node root, part;
    prc_api_write_node *root_children[1];

    memset(&tess[0], 0, sizeof(tess[0]));
    tess[0].kind = PRC_API_WRITE_TESS_KIND_COMPRESSED;
    tess[0].positions = part_positions;
    tess[0].num_positions = 3;
    tess[0].tri_indices = part_tri_indices;
    tess[0].num_triangles = 1;
    tess[0].face_tri_counts = &face_count;
    tess[0].num_faces = 1;
    tess[1] = markup_tess(el, n);
    memset(&ri, 0, sizeof(ri));
    ri.kind = PRC_API_WRITE_RI_SURFACE;
    ri.biased_tessellation_index = 1;
    memset(&markup, 0, sizeof(markup));
    markup.biased_tessellation_index = 2;
    markup.name = "stipples";
    memset(&part, 0, sizeof(part));
    part.name = "PART1";
    part.part_name = "part1body";
    part.rep_items = &ri;
    part.num_rep_items = 1;
    part.markups = &markup;
    part.num_markups = 1;
    memset(&root, 0, sizeof(root));
    root.name = "ROOT";
    root.has_empty_part = 1;
    root_children[0] = &part;
    root.children = root_children;
    root.num_children = 1;
    return prc_api_write_prc_buffer(ctx, "model", &root, tess, 2, buf, size);
}

int
main(void)
{
    static const double square[12] = { 0, 0, 0, 10, 0, 0, 10, 10, 0, 0, 10, 0 };
    static const double diagonal[6] = { 0, 0, 1, 10, 10, 1 };
    static const double line_a[6] = { 0, -5, 0, 10, -5, 0 };
    static const double line_b[9] = { 0, -8, 0, 10, -8, 0, 10, -12, 0 };
    static const double line_c[9] = { 0, -15, 0, 10, -15, 0, 10, -19, 0 };
    static const double two_one[2] = { 2.0, 1.0 };
    static const double dash_dot[4] = { 4.0, 1.0, 1.0, 1.0 };
    static const double bad_one[1] = { 2.0 };
    static const double bad_neg[2] = { 2.0, -1.0 };
    static const double bad_zero[2] = { 0.0, 0.0 };
    static const double origin[3] = { 0, 0, 0 };

    prc_context *ctx;
    prc_api_write_markup_element el[5];
    uint8_t *buf = NULL;
    size_t size = 0;
    FILE *fid;
    prc_api_data data;
    prc_api_product *tree = NULL;
    uint32_t np = 0, npr = 0, nm = 0, nt = 0, nl = 0, nx = 0, k;
    prc_api_tess *tesses;
    prc_api_tess *mt = NULL;
    uint32_t dashes[8];
    uint32_t found = 0;
    size_t p;

    PRC_TEST_BEGIN("test_markup_write_stipple");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(el, 0, sizeof(el));
    el[0].kind = PRC_API_WRITE_MARKUP_STROKE;
    el[0].positions = square; el[0].num_vertices = 4; el[0].is_closed = 1;
    el[0].has_color = 1; el[0].color[0] = 1.0f;
    el[0].has_line_stipple = 1; el[0].stipple_lengths = two_one; el[0].num_stipple_lengths = 2;
    el[1].kind = PRC_API_WRITE_MARKUP_STROKE;
    el[1].positions = diagonal; el[1].num_vertices = 2;
    el[1].has_color = 1; el[1].color[2] = 1.0f;
    el[1].has_line_stipple = 1; el[1].stipple_lengths = two_one; el[1].num_stipple_lengths = 2;
    el[2].kind = PRC_API_WRITE_MARKUP_STROKE;
    el[2].positions = line_a; el[2].num_vertices = 2;
    el[3].kind = PRC_API_WRITE_MARKUP_STROKE;
    el[3].positions = line_b; el[3].num_vertices = 3;
    el[3].has_line_stipple = 1; el[3].stipple_lengths = dash_dot; el[3].num_stipple_lengths = 4;
    el[4].kind = PRC_API_WRITE_MARKUP_STROKE;
    el[4].positions = line_c; el[4].num_vertices = 3;
    el[4].has_line_stipple = 1;

    PRC_ASSERT_EQ(write_with(ctx, el, 5, &buf, &size), 0);
    PRC_ASSERT_NOT_NULL(buf);
    fid = fopen(TEST_FILENAME, "wb");
    PRC_ASSERT_NOT_NULL(fid);
    PRC_ASSERT_EQ(fwrite(buf, 1, size, fid), size);
    fclose(fid);
    prc_api_write_prc_buffer_free(ctx, buf);

    data = prc_api_open_contents(ctx, TEST_FILENAME);
    if (data == NULL)
        prc_api_print_error_stack(ctx);
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT_EQ(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm), 0);
    PRC_ASSERT_EQ(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm), 0);
    PRC_ASSERT_EQ(prc_api_get_number_tessellations(ctx, data, tree, &nt, &nl, &nx, 0), 0);
    tesses = (prc_api_tess *)calloc(nt, sizeof(prc_api_tess));
    PRC_ASSERT_NOT_NULL(tesses);
    for (k = 0; k < nt; k++)
    {
        uint8_t has_lines = 0;
        uint32_t nf = prc_api_get_number_faces(ctx, data, k);

        tesses[k].num_faces = nf;
        tesses[k].tess_faces = (prc_api_face *)calloc(nf ? nf : 1, sizeof(prc_api_face));
        PRC_ASSERT_NOT_NULL(tesses[k].tess_faces);
        PRC_ASSERT_EQ(prc_api_initialize_tessellation(ctx, data, tree, k, &tesses[k], NULL, &has_lines), 0);
        if (tesses[k].type == PRC_API_TESS_MarkUp)
        {
            PRC_ASSERT_EQ(prc_api_get_tessellation_vertices(ctx, data, k, 0, NULL, &tesses[k]), 0);
            mt = &tesses[k];
        }
    }
    PRC_ASSERT_NOT_NULL(mt);

    printf("  sub-case: each stroke reads back dashed or solid as written, and the one after a stipple is read\n");
    PRC_ASSERT_EQ(mt->num_line_primitives, 5u);
    for (p = 0; p < mt->num_line_primitives; p++)
    {
        prc_api_graphic_primitive prim;

        PRC_ASSERT_EQ(prc_api_get_graphics_primitive(ctx, data, mt, 0, p, &prim), 0);
        dashes[found++] = (prim.type == PRC_API_LINE) ? (uint32_t)(prim.num_indices / 2) : 0;
    }
    PRC_ASSERT_EQ(dashes[0], 116u);  /* the square: 4 segments of 29 repeats of one dash */
    PRC_ASSERT_EQ(dashes[1], 29u);   /* the diagonal: 1 segment */
    PRC_ASSERT_EQ(dashes[2], 0u);    /* no stipple: a solid line */
    PRC_ASSERT_EQ(dashes[3], 116u);  /* 2 segments of 29 repeats of two dashes */
    PRC_ASSERT_EQ(dashes[4], 58u);   /* Acrobat's own dash: 2 segments of 29 */

    printf("  sub-case: the file holds the two line patterns the strokes name, the same one only once\n");
    {
        const prc_data *pd = (const prc_data *)data;
        const prc_file_struct_internal_global_data *g;

        PRC_ASSERT(pd->file_structure_count >= 1);
        PRC_ASSERT_NOT_NULL(pd->file_struct[0].globals);
        g = &pd->file_struct[0].globals->global_data;
        PRC_ASSERT_EQ(g->line_pattern_count, 2u);
        PRC_ASSERT_EQ(g->line_patterns[0].number_of_elements, 2u);
        PRC_ASSERT(g->line_patterns[0].lengths[0] == 2.0 && g->line_patterns[0].lengths[1] == 1.0);
        PRC_ASSERT_EQ(g->line_patterns[1].number_of_elements, 4u);
        PRC_ASSERT(g->line_patterns[1].lengths[0] == 4.0 && g->line_patterns[1].lengths[3] == 1.0);
        /* each pattern is named by a style of its own, and no style names a pattern it does not have */
        {
            uint32_t named = 0;

            for (k = 0; k < g->style_count; k++)
                if (g->styles[k].biased_pattern_index != 0)
                {
                    PRC_ASSERT(g->styles[k].biased_pattern_index <= g->line_pattern_count);
                    named++;
                }
            PRC_ASSERT_EQ(named, 2u);
        }
    }

    prc_api_release_data(ctx, data, tesses, nt, NULL, 0, NULL, 0, tree);
    remove(TEST_FILENAME);

    printf("  sub-case: what cannot be written is refused, and nothing is written\n");
    {
        prc_api_write_markup_element bad[1];

        memset(bad, 0, sizeof(bad));
        bad[0].kind = PRC_API_WRITE_MARKUP_STROKE;
        bad[0].positions = line_a; bad[0].num_vertices = 2;
        bad[0].has_line_stipple = 1;

        /* one length */
        bad[0].stipple_lengths = bad_one; bad[0].num_stipple_lengths = 1;
        buf = NULL;
        PRC_ASSERT(write_with(ctx, bad, 1, &buf, &size) != 0);
        PRC_ASSERT(buf == NULL);
        /* a negative length */
        bad[0].stipple_lengths = bad_neg; bad[0].num_stipple_lengths = 2;
        PRC_ASSERT(write_with(ctx, bad, 1, &buf, &size) != 0);
        /* lengths that are all 0 */
        bad[0].stipple_lengths = bad_zero; bad[0].num_stipple_lengths = 2;
        PRC_ASSERT(write_with(ctx, bad, 1, &buf, &size) != 0);
        /* lengths with no count */
        bad[0].stipple_lengths = two_one; bad[0].num_stipple_lengths = 0;
        PRC_ASSERT(write_with(ctx, bad, 1, &buf, &size) != 0);
        /* inside a billboard block */
        bad[0].stipple_lengths = two_one; bad[0].num_stipple_lengths = 2;
        bad[0].block = PRC_API_WRITE_MARKUP_FRAME_DRAW;
        memcpy(bad[0].block_origin, origin, sizeof(origin));
        PRC_ASSERT(write_with(ctx, bad, 1, &buf, &size) != 0);
        /* on filled triangles */
        bad[0].block = PRC_API_WRITE_MARKUP_NO_BLOCK;
        bad[0].kind = PRC_API_WRITE_MARKUP_TRIANGLES;
        bad[0].positions = square; bad[0].num_vertices = 3;
        PRC_ASSERT(write_with(ctx, bad, 1, &buf, &size) != 0);
        /* and the same stroke without the stipple is written */
        bad[0].kind = PRC_API_WRITE_MARKUP_STROKE;
        bad[0].positions = line_a; bad[0].num_vertices = 2;
        bad[0].has_line_stipple = 0;
        PRC_ASSERT_EQ(write_with(ctx, bad, 1, &buf, &size), 0);
        PRC_ASSERT_NOT_NULL(buf);
        prc_api_write_prc_buffer_free(ctx, buf);
    }

    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    PRC_TEST_END;
}
