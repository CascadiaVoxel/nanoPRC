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

/* pdf_get_file_id and pdf_get_file_id_from_object: the trailer /ID array may
   hold hex strings <...> or literal strings (...). Both are valid PDF.

   The literal case is taken from a real file, a published standard whose
   trailer reads /ID [(\343\357\213E\200\3657...) (...)]. Before literal
   strings were accepted, that file failed to open with "Did not find < at
   start of hex string". */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_pdf.h"
#include "prc_api.h"

/* Set by tests/CMakeLists.txt; the default is for a build run from the
   repository root. */
#ifndef PRC_TEST_EXAMPLES_DIR
#define PRC_TEST_EXAMPLES_DIR "examples"
#endif

static int
read_trailer_id(prc_context *ctx, const char *text, uint8_t *id, uint32_t *id_len)
{
    return pdf_get_file_id(ctx, (uint8_t *)text, (uint32_t)strlen(text), id, id_len);
}

/* The literal /ID from the motivating file. \3657 is the octal byte \365
   followed by the character 7: an octal escape takes at most three digits. */
static void
test_literal_id_in_trailer(prc_context *ctx)
{
    static const char text[] =
        "trailer\n"
        "<</Size 10/Root 1 0 R/Info 2 0 R"
        "/ID [(\\343\\357\\213E\\200\\3657\\031x;\\257\\253\\203f\\317\\274)"
        " (\\323 rm\\360\\320MI\\213\\255\\216j<%*\\273)]>>\n"
        "startxref\n"
        "116\n"
        "%%EOF\n";
    static const uint8_t expected[16] = {
        0xe3, 0xef, 0x8b, 0x45, 0x80, 0xf5, 0x37, 0x19,
        0x78, 0x3b, 0xaf, 0xab, 0x83, 0x66, 0xcf, 0xbc
    };
    uint8_t id[PDF_MAX_DICT_VALUE];
    uint32_t id_len = 0;

    PRC_ASSERT_EQ(read_trailer_id(ctx, text, id, &id_len), 1);
    PRC_ASSERT_EQ(id_len, 16);
    PRC_ASSERT(memcmp(id, expected, 16) == 0);
}

/* The hex form still reads as before */
static void
test_hex_id_in_trailer(prc_context *ctx)
{
    static const char text[] =
        "trailer\n"
        "<</Size 10/Root 1 0 R"
        "/ID [<E3EF8B4580F53719783BAFAB8366CFBC> <d3206d6df0d04d498badd8e6a3c252ab>]>>\n"
        "startxref\n"
        "116\n"
        "%%EOF\n";
    static const uint8_t expected[16] = {
        0xe3, 0xef, 0x8b, 0x45, 0x80, 0xf5, 0x37, 0x19,
        0x78, 0x3b, 0xaf, 0xab, 0x83, 0x66, 0xcf, 0xbc
    };
    uint8_t id[PDF_MAX_DICT_VALUE];
    uint32_t id_len = 0;

    PRC_ASSERT_EQ(read_trailer_id(ctx, text, id, &id_len), 1);
    PRC_ASSERT_EQ(id_len, 16);
    PRC_ASSERT(memcmp(id, expected, 16) == 0);
}

/* Every kind of escape, balanced parentheses, a backslash before CR LF (the
   lines join, no byte), and a bare CR LF (one line feed). */
static void
test_literal_id_escapes(prc_context *ctx)
{
    static const char text[] =
        "trailer\n"
        "<</ID [(a\\(b\\)(c)\\\\\\n\\r\\t\\b\\f\\101\\0657\\q\\\r\nz\r\nw) (x)]>>\n"
        "startxref\n"
        "116\n"
        "%%EOF\n";
    static const uint8_t expected[] = {
        'a', '(', 'b', ')', '(', 'c', ')', '\\',
        0x0A, 0x0D, 0x09, 0x08, 0x0C, 'A', '5', '7', 'q',
        'z', 0x0A, 'w'
    };
    uint8_t id[PDF_MAX_DICT_VALUE];
    uint32_t id_len = 0;

    PRC_ASSERT_EQ(read_trailer_id(ctx, text, id, &id_len), 1);
    PRC_ASSERT_EQ(id_len, sizeof(expected));
    PRC_ASSERT(memcmp(id, expected, sizeof(expected)) == 0);
}

/* A trailer with no /ID still reports none */
static void
test_no_id_in_trailer(prc_context *ctx)
{
    static const char text[] =
        "trailer\n"
        "<</Size 10/Root 1 0 R>>\n"
        "startxref\n"
        "116\n"
        "%%EOF\n";
    uint8_t id[PDF_MAX_DICT_VALUE];
    uint32_t id_len = 0;

    PRC_ASSERT_EQ(read_trailer_id(ctx, text, id, &id_len), 0);
    PRC_ASSERT_EQ(id_len, 0);
}

/* A cross-reference stream carries the /ID in its own dictionary */
static void
test_literal_id_in_xref_stream(prc_context *ctx)
{
    static const char text[] =
        "12 0 obj\n"
        "<</Type/XRef/Size 13/ID [(\\001\\002ab) (cd)]>>\n"
        "stream\n"
        "endstream\n"
        "endobj\n";
    static const uint8_t expected[] = { 0x01, 0x02, 'a', 'b' };
    uint8_t id[PDF_MAX_DICT_VALUE];
    uint32_t id_len = 0;

    PRC_ASSERT_EQ(pdf_get_file_id_from_object(ctx, (uint8_t *)text,
                  (uint8_t *)text + strlen(text), id, &id_len), 1);
    PRC_ASSERT_EQ(id_len, sizeof(expected));
    PRC_ASSERT(memcmp(id, expected, sizeof(expected)) == 0);
}

/* examples/cube.pdf has one 3D view, named Default. It must be returned:
   a good view used to be dropped by the same test that drops a view with no
   camera matrix. */
static void
test_example_view_returned(prc_context *ctx)
{
    prc_api_data data;
    char *name = NULL;
    double *m = NULL;
    double z = 0.0;
    prc_api_view view;

    printf("  sub-case: the 3D view in examples/cube.pdf is returned\n");
    data = prc_api_open_contents(ctx, PRC_TEST_EXAMPLES_DIR "/cube.pdf");
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT_EQ(prc_api_get_number_of_view(ctx, data), 1);
    PRC_ASSERT_EQ(prc_api_get_view(ctx, data, 0, &view), 0);
    PRC_ASSERT_NOT_NULL(view.external_name);
    PRC_ASSERT(strcmp(view.external_name, "Default") == 0);
    PRC_ASSERT_NOT_NULL(view.camera_to_world_matrix);
    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);
}

/* A 3D view name in UTF-16 (FE FF, then two bytes per character) whose
   characters lie outside Latin-1. The reader keeps the low byte of each, so
   three characters give a three-byte name. The copy used to write both bytes
   of any character whose high byte was not 0, past the end of the name. */
static void
test_utf16_view_name(prc_context *ctx)
{
    static const double pos[9] = { 0, 0, 0,  1, 0, 0,  0, 1, 0 };
    static const uint32_t tri[3] = { 0, 1, 2 };
    static const uint32_t counts[1] = { 1 };
    static const char vname[] = "\xFE\xFF\x04\x1F\x04\x30\x41\x42";
    prc_api_write_tessellation t;
    prc_api_write_rep_item ri;
    prc_api_write_node leaf, root, *kids[1];
    prc_pdf_view_spec view;
    prc_pdf_write_options opts;
    prc_api_view api_view;
    uint8_t *buf = NULL;
    size_t size = 0;
    prc_api_data data;
    char *name = NULL;
    double *m = NULL;
    double z = 0.0;

    printf("  sub-case: UTF-16 view name outside Latin-1\n");
    memset(&t, 0, sizeof(t));
    t.kind = PRC_API_WRITE_TESS_KIND_TRIANGLES;
    t.positions = pos;
    t.num_positions = 3;
    t.tri_indices = tri;
    t.num_triangles = 1;
    t.face_tri_counts = counts;
    t.num_faces = 1;
    t.must_calculate_normals = 1;
    memset(&ri, 0, sizeof(ri));
    ri.kind = PRC_API_WRITE_RI_SURFACE;
    ri.biased_tessellation_index = 1;
    memset(&leaf, 0, sizeof(leaf));
    leaf.rep_items = &ri;
    leaf.num_rep_items = 1;
    leaf.bbox_max[0] = leaf.bbox_max[1] = 1.0;
    kids[0] = &leaf;
    memset(&root, 0, sizeof(root));
    root.name = "root";
    root.children = kids;
    root.num_children = 1;
    root.bbox_max[0] = root.bbox_max[1] = 1.0;
    PRC_ASSERT_EQ(prc_api_write_prc_buffer(ctx, "view_name", &root, &t, 1, &buf, &size), 0);

    memset(&view, 0, sizeof(view));
    view.name = vname;
    view.eye[2] = 5.0;
    view.up[1] = 1.0;
    view.is_default = 1;
    memset(&opts, 0, sizeof(opts));
    opts.views = &view;
    opts.num_views = 1;
    PRC_ASSERT_EQ(prc_api_pdf_embed_prc(ctx, "test_view_name.pdf", buf, size, &opts), 0);
    prc_api_write_prc_buffer_free(ctx, buf);

    data = prc_api_open_contents(ctx, "test_view_name.pdf");
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT(prc_api_get_number_of_view(ctx, data) >= 1);
    PRC_ASSERT_EQ(prc_api_get_view(ctx, data, 0, &api_view), 0);
    PRC_ASSERT_NOT_NULL(api_view.external_name);
    PRC_ASSERT_EQ(strlen(api_view.external_name), 3);
    PRC_ASSERT(api_view.external_name[0] == 0x1F && api_view.external_name[1] == 0x30 && api_view.external_name[2] == 0x42);
    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);
    remove("test_view_name.pdf");
}

int
main(void)
{
    prc_context *ctx;

    PRC_TEST_BEGIN("test_pdf_file_id");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    test_literal_id_in_trailer(ctx);
    test_hex_id_in_trailer(ctx);
    test_literal_id_escapes(ctx);
    test_no_id_in_trailer(ctx);
    test_literal_id_in_xref_stream(ctx);
    test_example_view_returned(ctx);
    test_utf16_view_name(ctx);

    prc_release_context(ctx);

    PRC_TEST_END;
}
