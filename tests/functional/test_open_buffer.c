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
    along with nanoPRC. If not, see <https://gnu.org>.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "prc_api.h"

#ifndef EXAMPLE_CUBE_PDF
#define EXAMPLE_CUBE_PDF "examples/cube.pdf"
#endif

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL (%s:%d): %s\n", __FILE__, __LINE__, (msg)); \
            return 1;                                                         \
        }                                                                     \
    } while (0)

static int
read_entire_file(const char *path, uint8_t **out_buf, size_t *out_size)
{
    FILE *fp = fopen(path, "rb");
    long len;
    uint8_t *buf;
    size_t nread;

    if (fp == NULL)
        return -1;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return -1;
    }
    len = ftell(fp);
    if (len <= 0) {
        fclose(fp);
        return -1;
    }
    rewind(fp);

    buf = (uint8_t *)malloc((size_t)len);
    if (buf == NULL) {
        fclose(fp);
        return -1;
    }

    nread = fread(buf, 1, (size_t)len, fp);
    fclose(fp);
    if (nread != (size_t)len) {
        free(buf);
        return -1;
    }

    *out_buf = buf;
    *out_size = (size_t)len;
    return 0;
}

typedef struct
{
    uint32_t num_parts;
    uint32_t num_products;
    uint32_t num_markups;
    uint32_t num_tess;
    uint32_t num_line_tess;
    uint32_t num_exact_tess;
    uint32_t first_face_count;
    uint32_t first_vertex_count;
    float    first_pos[3];
} parsed_summary;

static int
inspect_loaded_data(prc_context *ctx, prc_api_data data, parsed_summary *out)
{
    prc_api_product *tree = NULL;
    prc_api_tess *tess = NULL;
    prc_api_tess *line_tess = NULL;
    uint32_t i;

    memset(out, 0, sizeof(*out));

    CHECK(prc_api_prep_model_tree(ctx, data, &out->num_parts,
        &out->num_products, &out->num_markups) == 0,
        "prc_api_prep_model_tree failed");
    CHECK(prc_api_create_model_tree(ctx, data, &tree, out->num_parts,
        out->num_products, out->num_markups) == 0,
        "prc_api_create_model_tree failed");
    CHECK(tree != NULL, "model tree root is NULL");

    CHECK(prc_api_get_number_tessellations(ctx, data, tree, &out->num_tess,
        &out->num_line_tess,
        &out->num_exact_tess, 0) == 0,
        "prc_api_get_number_tessellations failed");

    if (out->num_tess > 0) {
        tess = (prc_api_tess *)calloc(out->num_tess, sizeof(prc_api_tess));
        CHECK(tess != NULL, "calloc tess failed");
    }
    if (out->num_line_tess > 0) {
        line_tess = (prc_api_tess *)calloc(out->num_line_tess, sizeof(prc_api_tess));
        CHECK(line_tess != NULL, "calloc line_tess failed");
    }

    for (i = 0; i < out->num_tess; i++) {
        uint8_t has_line = 0;
        prc_api_tess *lt = (i < out->num_line_tess) ? &line_tess[i] : NULL;
        uint32_t num_faces;
        uint32_t f;

        CHECK(prc_api_initialize_tessellation(ctx, data, tree, i,
            &tess[i], lt, &has_line) == 0,
            "prc_api_initialize_tessellation failed");

        num_faces = prc_api_get_number_faces(ctx, data, i);
        tess[i].num_faces = num_faces;
        if (num_faces > 0) {
            tess[i].tess_faces = (prc_api_face *)calloc(num_faces, sizeof(prc_api_face));
            CHECK(tess[i].tess_faces != NULL, "calloc tess_faces failed");
        }

        for (f = 0; f < num_faces; f++) {
            CHECK(prc_api_get_tessellation_vertices(ctx, data, i, f,
                &tess[i].tess_faces[f],
                &tess[i]) == 0,
                "prc_api_get_tessellation_vertices failed");
        }

        if (i == 0) {
            out->first_face_count = num_faces;
            if (tess[i].tess_vertices.num_vertices > 0 &&
                tess[i].tess_vertices.vertices != NULL) {
                out->first_vertex_count = (uint32_t)tess[i].tess_vertices.num_vertices;
                memcpy(out->first_pos,
                    tess[i].tess_vertices.vertices[0].position,
                    sizeof(float) * 3);
            }
            else if (num_faces > 0 && tess[i].tess_faces != NULL) {
                uint32_t total_v = 0;
                for (f = 0; f < num_faces; f++)
                    total_v += (uint32_t)tess[i].tess_faces[f].face_vertices.num_vertices;
                out->first_vertex_count = total_v;
                if (tess[i].tess_faces[0].face_vertices.num_vertices > 0 &&
                    tess[i].tess_faces[0].face_vertices.vertices != NULL) {
                    memcpy(out->first_pos,
                        tess[i].tess_faces[0].face_vertices.vertices[0].position,
                        sizeof(float) * 3);
                }
            }
        }
    }

    prc_api_release_data(ctx, data, tess, out->num_tess,
        line_tess, out->num_line_tess, NULL, 0, tree);
    for (i = 0; i < out->num_tess; i++)
        free(tess[i].tess_faces);
    free(tess);
    free(line_tess);
    return 0;
}

static int
test_invalid_inputs(void)
{
    prc_context *ctx = prc_api_new_context(NULL);
    const uint8_t tiny[3] = { 'P', 'R', 'C' };
    const uint8_t junk[8] = { 'N', 'O', 'T', '_', 'P', 'R', 'C', '!' };

    CHECK(ctx != NULL, "prc_api_new_context failed");
    CHECK(prc_api_open_buffer(NULL, junk, sizeof(junk)) == NULL,
        "expected NULL for NULL context");
    CHECK(prc_api_open_buffer(ctx, NULL, 16) == NULL,
        "expected NULL for NULL buffer");
    CHECK(prc_api_open_buffer(ctx, junk, 0) == NULL,
        "expected NULL for zero-length buffer");
    CHECK(prc_api_open_buffer(ctx, tiny, sizeof(tiny)) == NULL,
        "expected NULL for < 4 byte buffer");
    CHECK(prc_api_open_buffer(ctx, junk, sizeof(junk)) == NULL,
        "expected NULL for unrecognized header");

    prc_api_print_error_stack(ctx);
    CHECK(prc_api_release_context(ctx) == 0,
        "memory leak detected on invalid input error paths");
    return 0;
}

static int
test_pdf_file_vs_buffer(void)
{
    uint8_t *pdf_bytes = NULL;
    size_t pdf_size = 0;
    prc_context *ctx_file = NULL;
    prc_context *ctx_buf = NULL;
    prc_api_data data_file = NULL;
    prc_api_data data_buf = NULL;
    parsed_summary sum_file;
    parsed_summary sum_buf;
    int k;

    CHECK(read_entire_file(EXAMPLE_CUBE_PDF, &pdf_bytes, &pdf_size) == 0,
        "failed to read EXAMPLE_CUBE_PDF into memory");

    ctx_file = prc_api_new_context(NULL);
    CHECK(ctx_file != NULL, "new context (file) failed");
    data_file = prc_api_open_contents(ctx_file, EXAMPLE_CUBE_PDF);
    CHECK(data_file != NULL, "prc_api_open_contents(cube.pdf) failed");
    CHECK(inspect_loaded_data(ctx_file, data_file, &sum_file) == 0,
        "inspect_loaded_data(file) failed");
    CHECK(prc_api_release_context(ctx_file) == 0,
        "memory leak detected in file context");

    ctx_buf = prc_api_new_context(NULL);
    CHECK(ctx_buf != NULL, "new context (buffer) failed");
    data_buf = prc_api_open_buffer(ctx_buf, pdf_bytes, pdf_size);
    free(pdf_bytes); /* Caller frees buffer immediately after open */
    CHECK(data_buf != NULL, "prc_api_open_buffer(cube.pdf) failed");
    CHECK(inspect_loaded_data(ctx_buf, data_buf, &sum_buf) == 0,
        "inspect_loaded_data(buffer) failed");
    CHECK(prc_api_release_context(ctx_buf) == 0,
        "memory leak detected in buffer context");

    CHECK(sum_file.num_parts == sum_buf.num_parts, "num_parts mismatch");
    CHECK(sum_file.num_products == sum_buf.num_products, "num_products mismatch");
    CHECK(sum_file.num_markups == sum_buf.num_markups, "num_markups mismatch");
    CHECK(sum_file.num_tess == sum_buf.num_tess, "num_tess mismatch");
    CHECK(sum_file.first_face_count == sum_buf.first_face_count, "face count mismatch");
    CHECK(sum_file.first_vertex_count == sum_buf.first_vertex_count, "vertex count mismatch");
    CHECK(sum_file.first_vertex_count > 0, "expected non-zero vertices from cube.pdf");

    for (k = 0; k < 3; k++) {
        CHECK(fabsf(sum_file.first_pos[k] - sum_buf.first_pos[k]) < 1e-6f,
            "first vertex position mismatch between file and buffer open");
    }

    return 0;
}

static int
test_raw_prc_in_memory_roundtrip(void)
{
    static const double positions[9] = {
        0.0, 0.0, 0.0,
        1.0, 0.0, 0.0,
        0.0, 1.0, 0.0
    };
    static const uint32_t indices[3] = { 0, 1, 2 };
    static const uint32_t face_counts[1] = { 1 };

    prc_context *ctx;
    prc_api_write_tessellation wtess;
    prc_api_write_rep_item wri;
    prc_api_write_node wnode;
    uint8_t *prc_buf = NULL;
    size_t prc_size = 0;
    prc_api_data data;
    parsed_summary sum;

    memset(&wtess, 0, sizeof(wtess));
    wtess.kind = PRC_API_WRITE_TESS_KIND_TRIANGLES;
    wtess.positions = positions;
    wtess.num_positions = 3;
    wtess.tri_indices = indices;
    wtess.num_triangles = 1;
    wtess.face_tri_counts = face_counts;
    wtess.num_faces = 1;

    memset(&wri, 0, sizeof(wri));
    wri.kind = PRC_API_WRITE_RI_SURFACE;
    wri.biased_tessellation_index = 1;

    memset(&wnode, 0, sizeof(wnode));
    wnode.name = "TrianglePart";
    wnode.rep_items = &wri;
    wnode.num_rep_items = 1;
    wnode.bbox_max[0] = 1.0;
    wnode.bbox_max[1] = 1.0;

    ctx = prc_api_new_context(NULL);
    CHECK(ctx != NULL, "prc_api_new_context failed");

    CHECK(prc_api_write_prc_buffer(ctx, "InMemoryModel", &wnode,
        &wtess, 1, &prc_buf, &prc_size) == 0,
        "prc_api_write_prc_buffer failed");

    CHECK(prc_buf != NULL && prc_size > 0, "empty PRC buffer produced");
    data = prc_api_open_buffer(ctx, prc_buf, prc_size);
    prc_api_write_prc_buffer_free(ctx, prc_buf);
    CHECK(data != NULL, "prc_api_open_buffer on raw PRC stream failed");
    CHECK(prc_api_written_by_nanoprc(ctx, data) == 1,
        "expected prc_api_written_by_nanoprc == 1");
    CHECK(inspect_loaded_data(ctx, data, &sum) == 0,
        "inspect_loaded_data on raw PRC buffer failed");
    CHECK(sum.num_tess == 1 && sum.first_vertex_count == 3,
        "unexpected triangle count from raw PRC buffer");
    CHECK(prc_api_release_context(ctx) == 0,
        "memory leak detected in raw PRC buffer roundtrip");
    return 0;
}
int
main(void)
{
    if (test_invalid_inputs() != 0)
        return 1;
    if (test_pdf_file_vs_buffer() != 0)
        return 1;
    if (test_raw_prc_in_memory_roundtrip() != 0)
        return 1;
    printf("test_open_buffer: all checks passed\n");
    return 0;
}
