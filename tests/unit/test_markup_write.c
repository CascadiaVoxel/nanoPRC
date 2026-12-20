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

/* End-to-end round trip for PRC_API_WRITE_TESS_KIND_MARKUP (prc_write_markup_tess.c,
   the inverse of prc_decode_markup_tess.c): write a part with one markup attached (a
   lead-line stroke, a filled triangle arrowhead -- both the same colour, the second
   left to inherit it -- and a Frame Draw label), read the written file back through
   the public API exactly as a real caller would, and check every element reads back
   as what was written. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_context.h"
#include "prc_data.h"

static const char *TEST_FILENAME = "test_markup_write.prc";

static const prc_api_product *
find_by_name(const prc_api_product *p, const char *name)
{
    size_t i;

    if (p->name != NULL && strcmp(p->name, name) == 0)
        return p;
    for (i = 0; i < p->num_children; i++)
    {
        const prc_api_product *q = find_by_name(&p->children[i], name);

        if (q != NULL)
            return q;
    }
    return NULL;
}

/* The synthetic child node under a product that holds its markups (see
   prc_api_create_model_tree): markups surface on it, not on the product itself. */
static const prc_api_product *
find_markup_holder(const prc_api_product *under_name)
{
    size_t i;

    for (i = 0; i < under_name->num_children; i++)
        if (under_name->children[i].type == PRC_API_NODE_MARKUP)
            return &under_name->children[i];
    return NULL;
}

int
main(void)
{
    static const double part_positions[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    static const uint32_t part_tri_indices[3] = { 0, 1, 2 };
    /* A 2-point lead line, red, 2.0 line width. */
    static const double stroke_positions[6] = { 0, 0, 0, 5, 5, 0 };
    /* A filled triangle arrowhead at the lead line's end, same colour (inherited --
       has_color left 0). */
    static const double tri_positions[9] = { 5, 5, 0, 6, 5.5, 0, 5.5, 6, 0 };
    static const double frame_origin[3] = { 5, 5, 0 };

    prc_context *ctx;
    prc_api_write_tessellation tess[2];
    prc_api_write_rep_item ri;
    prc_api_write_markup_element elements[3];
    prc_api_write_markup markup;
    prc_api_write_node root, part;
    prc_api_write_node *root_children[1];
    uint32_t face_count = 1;
    uint8_t *buf = NULL;
    size_t buf_size = 0;
    FILE *fid;
    prc_api_data data;
    prc_api_product *model_tree = NULL;
    const prc_api_product *part_node, *markup_holder;
    uint32_t num_parts = 0, num_products = 0, num_markups = 0;
    uint32_t num_tess = 0, num_line_tess = 0, num_exact = 0;
    prc_api_tess *tesses;
    uint32_t k;
    prc_api_tess *markup_tess = NULL;

    PRC_TEST_BEGIN("test_markup_write");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* tess[0]: the part's own triangle, written the ordinary way. */
    memset(&tess[0], 0, sizeof(tess[0]));
    tess[0].kind = PRC_API_WRITE_TESS_KIND_COMPRESSED;
    tess[0].positions = part_positions;
    tess[0].num_positions = 3;
    tess[0].tri_indices = part_tri_indices;
    tess[0].num_triangles = 1;
    tess[0].face_tri_counts = &face_count;
    tess[0].num_faces = 1;

    /* tess[1]: the markup -- a stroke, a triangle, and a Frame Draw label. */
    memset(elements, 0, sizeof(elements));
    elements[0].kind = PRC_API_WRITE_MARKUP_STROKE;
    elements[0].positions = stroke_positions;
    elements[0].num_vertices = 2;
    elements[0].has_color = 1;
    elements[0].color[0] = 1.0f; elements[0].color[1] = 0.0f; elements[0].color[2] = 0.0f;
    elements[0].has_line_width = 1;
    elements[0].line_width = 2.0;

    elements[1].kind = PRC_API_WRITE_MARKUP_TRIANGLES;
    elements[1].positions = tri_positions;
    elements[1].num_vertices = 3;
    /* has_color left 0: inherits the stroke's red. */

    elements[2].kind = PRC_API_WRITE_MARKUP_TEXT;
    elements[2].text = "Shaft RPM";
    elements[2].text_width = 42.0;
    elements[2].text_height = 8.0;
    elements[2].block = PRC_API_WRITE_MARKUP_FRAME_DRAW;
    memcpy(elements[2].block_origin, frame_origin, sizeof(frame_origin));

    memset(&tess[1], 0, sizeof(tess[1]));
    tess[1].kind = PRC_API_WRITE_TESS_KIND_MARKUP;
    tess[1].markup_elements = elements;
    tess[1].num_markup_elements = 3;
    tess[1].markup_label = "callout tessellation";

    memset(&ri, 0, sizeof(ri));
    ri.kind = PRC_API_WRITE_RI_SURFACE;
    ri.biased_tessellation_index = 1;

    memset(&markup, 0, sizeof(markup));
    markup.biased_tessellation_index = 2;
    markup.name = "callout1";
    markup.markup_type = PRC_API_WRITE_MARKUP_TYPE_TEXT;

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

    PRC_ASSERT_EQ(prc_api_write_prc_buffer(ctx, "model", &root, tess, 2, &buf, &buf_size), 0);
    PRC_ASSERT_NOT_NULL(buf);

    fid = fopen(TEST_FILENAME, "wb");
    PRC_ASSERT_NOT_NULL(fid);
    PRC_ASSERT_EQ(fwrite(buf, 1, buf_size, fid), buf_size);
    fclose(fid);
    prc_api_write_prc_buffer_free(ctx, buf);

    data = prc_api_open_contents(ctx, TEST_FILENAME);
    if (data == NULL)
        prc_api_print_error_stack(ctx);
    PRC_ASSERT_NOT_NULL(data);

    PRC_ASSERT_EQ(prc_api_prep_model_tree(ctx, data, &num_parts, &num_products, &num_markups), 0);
    PRC_ASSERT_EQ(num_markups, 1u);
    PRC_ASSERT_EQ(prc_api_create_model_tree(ctx, data, &model_tree, num_parts, num_products, num_markups), 0);
    PRC_ASSERT_NOT_NULL(model_tree);

    part_node = find_by_name(model_tree, "PART1");
    PRC_ASSERT_NOT_NULL(part_node);
    markup_holder = find_markup_holder(part_node);
    PRC_ASSERT_NOT_NULL(markup_holder);
    PRC_ASSERT_EQ(markup_holder->num_markups, 1u);
    PRC_ASSERT_NOT_NULL(markup_holder->markup[0].name);
    PRC_ASSERT(strcmp(markup_holder->markup[0].name, "callout1") == 0);

    PRC_ASSERT_EQ(prc_api_get_number_tessellations(ctx, data, model_tree,
        &num_tess, &num_line_tess, &num_exact, 0), 0);
    PRC_ASSERT_EQ(num_tess, 2u);

    tesses = (prc_api_tess *)calloc(num_tess, sizeof(prc_api_tess));
    PRC_ASSERT_NOT_NULL(tesses);
    for (k = 0; k < num_tess; k++)
    {
        uint8_t has_lines = 0;
        uint32_t nf = prc_api_get_number_faces(ctx, data, k);

        tesses[k].num_faces = nf;
        tesses[k].tess_faces = (prc_api_face *)calloc(nf ? nf : 1, sizeof(prc_api_face));
        PRC_ASSERT_NOT_NULL(tesses[k].tess_faces);
        PRC_ASSERT_EQ(prc_api_initialize_tessellation(ctx, data, model_tree, k, &tesses[k], NULL, &has_lines), 0);
        if (tesses[k].type == PRC_API_TESS_MarkUp)
        {
            PRC_ASSERT_EQ(prc_api_get_tessellation_vertices(ctx, data, k, 0, NULL, &tesses[k]), 0);
            markup_tess = &tesses[k];
        }
        else
        {
            uint32_t f;

            for (f = 0; f < nf; f++)
                PRC_ASSERT_EQ(prc_api_get_tessellation_vertices(ctx, data, k, f, &tesses[k].tess_faces[f], &tesses[k]), 0);
        }
    }
    PRC_ASSERT_NOT_NULL(markup_tess);
    PRC_ASSERT(markup_holder->markup[0].tess == markup_tess);

    printf("  sub-case: the stroke and the triangle both read back, the triangle in the stroke's colour\n");
    PRC_ASSERT_EQ(markup_tess->num_line_primitives, 2u);
    PRC_ASSERT_EQ(markup_tess->num_text_primitives, 1u);
    {
        prc_api_graphic_primitive stroke_prim, tri_prim;

        PRC_ASSERT_EQ(prc_api_get_graphics_primitive(ctx, data, markup_tess, 0, 0, &stroke_prim), 0);
        PRC_ASSERT_EQ(stroke_prim.type, PRC_API_LINE_STRIP);
        PRC_ASSERT_EQ(stroke_prim.num_indices, 2u);

        PRC_ASSERT_EQ(prc_api_get_graphics_primitive(ctx, data, markup_tess, 0, 1, &tri_prim), 0);
        PRC_ASSERT_EQ(tri_prim.type, PRC_API_TRIANGLES);
        PRC_ASSERT_EQ(tri_prim.num_indices, 3u);

        /* Both colours came from the same, single colour-table entry: the stroke's
           red, inherited by the triangle. */
        PRC_ASSERT(markup_tess->tess_vertices.vertices[stroke_prim.indices[0]].color[0] == 1.0f);
        PRC_ASSERT(markup_tess->tess_vertices.vertices[stroke_prim.indices[0]].color[1] == 0.0f);
        PRC_ASSERT(markup_tess->tess_vertices.vertices[tri_prim.indices[0]].color[0] == 1.0f);
        PRC_ASSERT(markup_tess->tess_vertices.vertices[tri_prim.indices[0]].color[1] == 0.0f);

        /* The stroke's own two vertices, in order. */
        PRC_ASSERT(markup_tess->tess_vertices.vertices[stroke_prim.indices[0]].position[0] == 0.0);
        PRC_ASSERT(markup_tess->tess_vertices.vertices[stroke_prim.indices[1]].position[0] == 5.0);
        PRC_ASSERT(markup_tess->tess_vertices.vertices[stroke_prim.indices[1]].position[1] == 5.0);
    }

    printf("  sub-case: the Frame Draw label reads back with its text, size and origin\n");
    {
        prc_api_text_primitive text;

        PRC_ASSERT_EQ(prc_api_get_text_primitive(ctx, data, markup_tess, 0, &text), 0);
        PRC_ASSERT_NOT_NULL(text.text);
        PRC_ASSERT(strcmp(text.text, "Shaft RPM") == 0);
        PRC_ASSERT(text.text_width == 42.0);
        PRC_ASSERT(text.text_height == 8.0);
        PRC_ASSERT_EQ(text.mode, PRC_API_TEXT_FRAME_DRAW_MODE);
        PRC_ASSERT(text.origin[0] == 5.0 && text.origin[1] == 5.0 && text.origin[2] == 0.0);
    }

    printf("  sub-case: a markup with text has the font its text selects, which Acrobat needs\n");
    {
        const prc_data *pd = (const prc_data *)data;
        const prc_markup_serialization_helper *help;

        PRC_ASSERT(pd->file_structure_count >= 1);
        PRC_ASSERT_NOT_NULL(pd->file_struct[0].globals);
        help = &pd->file_struct[0].globals->global_data.serialize_help;
        PRC_ASSERT_EQ(help->font_keys_count, 1u);
        PRC_ASSERT_NOT_NULL(help->font_keys_of_font[0].font_name.string);
        PRC_ASSERT(strcmp((const char *)help->font_keys_of_font[0].font_name.string, "Arial") == 0);
        PRC_ASSERT_EQ(help->font_keys_of_font[0].key_count, 1u);
        PRC_ASSERT_EQ(help->font_keys_of_font[0].font_key_list[0].font_size, 11u);
    }

    prc_api_release_data(ctx, data, tesses, num_tess, NULL, 0, NULL, 0, model_tree);
    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    remove(TEST_FILENAME);
    PRC_TEST_END;
}
