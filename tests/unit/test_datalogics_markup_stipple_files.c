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

/* The line stipple (extra-data type 12) in the Datalogics mkpstip files of 10 December 2026 (tests/fixtures/datalogics,
   with mkpstipple-README.md), and what Adobe Acrobat draws for each (the README's measurements):

   - a stipple in the entity's own form (one inner code to start, none to end) draws the lines inside it dashed;
   - the table's form (10 doubles, no inner code) draws no dashes, and the lines after it are read correctly;
   - the inner code is a line style counted from 1; code 0 is a dash and gap of equal length of Acrobat's own;
   - only the proportions of the style's line pattern are used, and 29 repeats of it are fitted to each segment;
   - a style with no line pattern takes the file's first pattern; with no patterns in the file the line is solid.

   A dashed line comes out of the API as one PRC_API_LINE primitive of independent segments (two indices each); a
   solid line as a line strip or loop. Each square has four segments, each polyline of mkpstip-r6-seglen three. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"

#ifndef PRC_TEST_FIXTURES_DIR
#define PRC_TEST_FIXTURES_DIR "tests/fixtures"
#endif
#define DL PRC_TEST_FIXTURES_DIR "/datalogics/"

#define MAX_LINES 32

typedef struct
{
    uint32_t count;           /* line primitives over every markup tessellation */
    uint32_t dashes[MAX_LINES]; /* per primitive, the dashes of a PRC_API_LINE one, or 0 for a solid line */
    float color[MAX_LINES][3];  /* per primitive, the colour of its first vertex */
} lines_found;

static void
find_lines(const char *file, lines_found *out)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_api_data data;
    prc_api_product *tree = NULL;
    uint32_t np = 0, npr = 0, nm = 0, nt = 0, nl = 0, nx = 0, k;
    uint8_t has_lines = 0;
    char path[1024];

    memset(out, 0, sizeof(*out));
    PRC_ASSERT_NOT_NULL(ctx);
    snprintf(path, sizeof(path), "%s%s", DL, file);
    data = prc_api_open_contents(ctx, path);
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm) >= 0);
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm) >= 0);
    PRC_ASSERT(prc_api_get_number_tessellations(ctx, data, tree, &nt, &nl, &nx, 0) >= 0);
    for (k = 0; k < nt; k++)
    {
        prc_api_tess *tess = (prc_api_tess *)calloc(1, sizeof(prc_api_tess));
        size_t p;

        PRC_ASSERT_NOT_NULL(tess);
        tess->num_faces = prc_api_get_number_faces(ctx, data, k);
        tess->tess_faces = (prc_api_face *)calloc(tess->num_faces ? tess->num_faces : 1, sizeof(prc_api_face));
        PRC_ASSERT_NOT_NULL(tess->tess_faces);
        PRC_ASSERT(prc_api_initialize_tessellation(ctx, data, tree, k, tess, NULL, &has_lines) >= 0);
        if (tess->type != PRC_API_TESS_MarkUp)
            continue;
        PRC_ASSERT(prc_api_get_tessellation_vertices(ctx, data, k, 0, NULL, tess) >= 0);
        for (p = 0; p < tess->num_line_primitives; p++)
        {
            prc_api_graphic_primitive prim;

            PRC_ASSERT(prc_api_get_graphics_primitive(ctx, data, tess, 0, p, &prim) >= 0);
            PRC_ASSERT(out->count < MAX_LINES);
            PRC_ASSERT(prim.num_indices > 0 && prim.indices[0] < tess->tess_vertices.num_vertices);
            memcpy(out->color[out->count], tess->tess_vertices.vertices[prim.indices[0]].color, 3 * sizeof(float));
            out->dashes[out->count++] = (prim.type == PRC_API_LINE) ? (uint32_t)(prim.num_indices / 2) : 0;
        }
    }
    /* the process ends here; the context and the tessellations are not released one by one */
}

/* How many of the line primitives have exactly this number of dashes (0 for a solid line) */
static uint32_t
having(const lines_found *f, uint32_t dashes)
{
    uint32_t k, n = 0;

    for (k = 0; k < f->count; k++)
        if (f->dashes[k] == dashes)
            n++;
    return n;
}

int
main(void)
{
    lines_found f;
    uint32_t k;

    PRC_TEST_BEGIN("Datalogics mkpstip files: the line stipple");

    printf("  mkpstip-control: no stipple, the square and the diagonal solid\n");
    find_lines("mkpstip-control.prc", &f);
    PRC_ASSERT_EQ(f.count, 2);
    PRC_ASSERT_EQ(having(&f, 0), 2);

    printf("  mkpstip-entity: the square dashed (4 segments of 29 dashes), the diagonal after it solid\n");
    find_lines("mkpstip-entity.prc", &f);
    PRC_ASSERT_EQ(f.count, 2);
    PRC_ASSERT_EQ(having(&f, 116), 1);
    PRC_ASSERT_EQ(having(&f, 0), 1);

    printf("  mkpstip-table: the table's form draws no dashes, and the diagonal after it is read\n");
    find_lines("mkpstip-table.prc", &f);
    PRC_ASSERT_EQ(f.count, 2);
    PRC_ASSERT_EQ(having(&f, 0), 2);

    /* Codes 0 to 5 are the red, orange, yellow, green, cyan and blue squares. Red is Acrobat's equal dash and gap;
       the others are the styles 1 to 5 (P2, P4 with two dashes in a repeat, P0, P1, and a style with no pattern,
       which takes the first pattern, P0) */
    printf("  mkpstip-r5-index: six squares, one dash in a repeat except the dash-dot of the yellow one (two)\n");
    find_lines("mkpstip-r5-index.prc", &f);
    PRC_ASSERT_EQ(f.count, 6);
    PRC_ASSERT_EQ(having(&f, 116), 5);
    PRC_ASSERT_EQ(having(&f, 232), 1);
    /* The one with two dashes in a repeat is the dash-dot pattern, which is the yellow square's style 2 */
    for (k = 0; k < f.count; k++)
        if (f.dashes[k] == 232)
            PRC_ASSERT(f.color[k][0] > 0.8f && f.color[k][1] > 0.7f && f.color[k][2] < 0.2f);

    printf("  mkpstip-r5-nopat: no line patterns: red is dashed, the other five squares solid\n");
    find_lines("mkpstip-r5-nopat.prc", &f);
    PRC_ASSERT_EQ(f.count, 6);
    PRC_ASSERT_EQ(having(&f, 116), 1);
    PRC_ASSERT_EQ(having(&f, 0), 5);

    printf("  mkpstip-r6-seglen: 29 repeats on each of the 3 segments of both polylines\n");
    find_lines("mkpstip-r6-seglen.prc", &f);
    PRC_ASSERT_EQ(f.count, 2);
    PRC_ASSERT_EQ(having(&f, 87), 2);

    PRC_TEST_END;
}
