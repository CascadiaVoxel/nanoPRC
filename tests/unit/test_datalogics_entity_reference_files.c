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

/* The files made by Datalogics for the TWG on 9 December 2026, with the result that Adobe Acrobat gives
   for each (tests/fixtures/datalogics, with their READMEs):

   csxfs: which FileStructure's reference coordinate systems an entity reference's index addresses.
   csxfs-control holds the reference in the item's own FileStructure and csxfs-ref in the one that
   declares it, over the item's. The item lands at system A (translate 40, 0, 0) for the control, and
   at system B (rotate 90 degrees about z, translate 0, -40, 0) for csxfs-ref: the declaring
   FileStructure's.

   refstyle4: a face that names its own style (red) under an entity reference that names blue. With
   neither colour flag on the reference the face's own style stands (red); with ChildHeritColor or with
   ParentHeritColor it is the reference's (blue). The slab is grey in all three. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"

#ifndef PRC_TEST_FIXTURES_DIR
#define PRC_TEST_FIXTURES_DIR "tests/fixtures"
#endif
#define DL PRC_TEST_FIXTURES_DIR "/datalogics/"

/* The representation item of that name, anywhere in the tree */
static const prc_api_part *
find_item(const prc_api_product *node, const char *name)
{
    size_t i;

    if (node->part != NULL)
    {
        for (i = 0; i < node->part->num_rep_items; i++)
        {
            const prc_api_part *item = &node->part->rep_items[i];

            if (item->name != NULL && strcmp(item->name, name) == 0)
                return item;
        }
    }
    for (i = 0; i < node->num_children; i++)
    {
        const prc_api_part *found = find_item(&node->children[i], name);

        if (found != NULL)
            return found;
    }
    return NULL;
}

/* Where a point of the item's own frame lands, by the item's placement */
static void
placed(prc_context *ctx, prc_api_data data, const prc_api_part *item, const double in[3], double out[3])
{
    prc_api_transform t;

    PRC_ASSERT_EQ(prc_api_get_item_placement(ctx, data, item, &t), 0);
    prc_api_transform_point(&t, in, out);
}

static void
check_csxfs(const char *file, int declaring)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_api_data data;
    prc_api_product *tree = NULL;
    uint32_t np = 0, npr = 0, nm = 0;
    const prc_api_part *item;
    double x[3] = { 1.0, 0.0, 0.0 }, y[3] = { 0.0, 1.0, 0.0 }, o[3];

    PRC_ASSERT_NOT_NULL(ctx);
    data = prc_api_open_contents(ctx, file);
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm) >= 0);
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm) >= 0);
    item = find_item(tree, "subject");
    PRC_ASSERT_NOT_NULL(item);

    if (!declaring)
    {
        /* A: translate (40, 0, 0) */
        placed(ctx, data, item, x, o);
        PRC_ASSERT_NEAR(o[0], 41.0, 1e-9);
        PRC_ASSERT_NEAR(o[1], 0.0, 1e-9);
        PRC_ASSERT_NEAR(o[2], 0.0, 1e-9);
        placed(ctx, data, item, y, o);
        PRC_ASSERT_NEAR(o[0], 40.0, 1e-9);
        PRC_ASSERT_NEAR(o[1], 1.0, 1e-9);
    }
    else
    {
        /* B: rotate 90 degrees about z, then translate (0, -40, 0): (1,0,0) -> (0,-39,0), (0,1,0) -> (-1,-40,0) */
        placed(ctx, data, item, x, o);
        PRC_ASSERT_NEAR(o[0], 0.0, 1e-9);
        PRC_ASSERT_NEAR(o[1], -39.0, 1e-9);
        PRC_ASSERT_NEAR(o[2], 0.0, 1e-9);
        placed(ctx, data, item, y, o);
        PRC_ASSERT_NEAR(o[0], -1.0, 1e-9);
        PRC_ASSERT_NEAR(o[1], -40.0, 1e-9);
    }
    prc_api_release_context(ctx);
}

/* The colour that the first face of the rep item's tessellation is drawn in */
static void
face_colour(const char *file, const char *item_name, float rgb[3])
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_api_data data;
    prc_api_product *tree = NULL;
    uint32_t np = 0, npr = 0, nm = 0, nt = 0, nl = 0, ne = 0, k, want;
    const prc_api_part *item;
    prc_api_tess *tesses;
    prc_api_material material;
    uint8_t has_lines = 0;

    PRC_ASSERT_NOT_NULL(ctx);
    data = prc_api_open_contents(ctx, file);
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm) >= 0);
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm) >= 0);
    item = find_item(tree, item_name);
    PRC_ASSERT_NOT_NULL(item);
    PRC_ASSERT(item->biased_tess_index > 0);
    want = item->biased_tess_index - 1;
    PRC_ASSERT(prc_api_get_number_tessellations(ctx, data, tree, &nt, &nl, &ne, 0) >= 0);
    PRC_ASSERT(want < nt);
    tesses = (prc_api_tess *)calloc(nt, sizeof(prc_api_tess));
    PRC_ASSERT_NOT_NULL(tesses);
    for (k = 0; k <= want; k++)
    {
        uint32_t nf = prc_api_get_number_faces(ctx, data, k), j;

        tesses[k].num_faces = nf;
        tesses[k].tess_faces = (prc_api_face *)calloc(nf ? nf : 1, sizeof(prc_api_face));
        PRC_ASSERT_NOT_NULL(tesses[k].tess_faces);
        PRC_ASSERT(prc_api_initialize_tessellation(ctx, data, tree, k, &tesses[k], NULL, &has_lines) >= 0);
        for (j = 0; j < nf; j++)
            PRC_ASSERT(prc_api_get_tessellation_vertices(ctx, data, k, j, tesses[k].tess_faces + j, &tesses[k]) >= 0);
    }
    PRC_ASSERT(tesses[want].num_faces >= 1);
    memset(&material, 0, sizeof(material));
    prc_api_get_face_material(ctx, &tesses[want], &material, 0);
    rgb[0] = material.diffuse[0];
    rgb[1] = material.diffuse[1];
    rgb[2] = material.diffuse[2];
    /* the process ends here; the context and the tessellations are not released one by one */
}

static void
expect(const char *file, const char *item, float r, float g, float b)
{
    float c[3];

    face_colour(file, item, c);
    PRC_ASSERT_NEAR(c[0], r, 0.01);
    PRC_ASSERT_NEAR(c[1], g, 0.01);
    PRC_ASSERT_NEAR(c[2], b, 0.01);
}

/* Green in the refdup files: the green component leads */
static void
expect_green(const char *file)
{
    float c[3];

    face_colour(file, "subject", c);
    PRC_ASSERT(c[1] > c[0] + 0.3f && c[1] > c[2] + 0.2f);
}

/* Whether the item is drawn: the model tree's resolved visibility */
static int
item_visible(const char *file, const char *item_name)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_api_data data;
    prc_api_product *tree = NULL;
    uint32_t np = 0, npr = 0, nm = 0;
    const prc_api_part *item;

    PRC_ASSERT_NOT_NULL(ctx);
    data = prc_api_open_contents(ctx, file);
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm) >= 0);
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm) >= 0);
    item = find_item(tree, item_name);
    PRC_ASSERT_NOT_NULL(item);
    return item->visible ? 1 : 0;
}

/* refdup-lcs: A translates (+40, 0, 0), B translates (0, +40, 0); the last (B) applies, not composed */
static void
check_lcs(const char *file)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_api_data data;
    prc_api_product *tree = NULL;
    uint32_t np = 0, npr = 0, nm = 0;
    const prc_api_part *item;
    double o3[3] = { 0.0, 0.0, 0.0 }, o[3];

    PRC_ASSERT_NOT_NULL(ctx);
    data = prc_api_open_contents(ctx, file);
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm) >= 0);
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm) >= 0);
    item = find_item(tree, "subject");
    PRC_ASSERT_NOT_NULL(item);
    placed(ctx, data, item, o3, o);
    PRC_ASSERT_NEAR(o[0], 0.0, 1e-9);
    PRC_ASSERT_NEAR(o[1], 40.0, 1e-9);
    PRC_ASSERT_NEAR(o[2], 0.0, 1e-9);
    prc_api_release_context(ctx);
}

int
main(void)
{
    PRC_TEST_BEGIN("Datalogics entity reference files: csxfs, refstyle4, refdup");

    printf("  csxfs-control: A\n");
    check_csxfs(DL "csxfs-control.prc", 0);
    printf("  csxfs-ref: B, the declaring FileStructure's system\n");
    check_csxfs(DL "csxfs-ref.prc", 1);

    /* RED is (0.85, 0.12, 0.10), BLUE (0.10, 0.25, 0.85), GREY (0.62, 0.64, 0.66) */
    printf("  refstyle4-face-noflag: red\n");
    expect(DL "refstyle4-face-noflag.prc", "subject", 0.85f, 0.12f, 0.10f);
    printf("  refstyle4-face-childherit: blue\n");
    expect(DL "refstyle4-face-childherit.prc", "subject", 0.10f, 0.25f, 0.85f);
    printf("  refstyle4-face-parentherit: blue\n");
    expect(DL "refstyle4-face-parentherit.prc", "subject", 0.10f, 0.25f, 0.85f);
    printf("  the slab is grey in all three\n");
    expect(DL "refstyle4-face-noflag.prc", "slab", 0.62f, 0.64f, 0.66f);
    expect(DL "refstyle4-face-childherit.prc", "slab", 0.62f, 0.64f, 0.66f);
    expect(DL "refstyle4-face-parentherit.prc", "slab", 0.62f, 0.64f, 0.66f);

    /* refdup: two entity references that name the same item. Acrobat applies the LAST one (10 December
       2026): in colour, in Removed (both orders) and in coordinate system, not composed, and a colour
       flag on the earlier one does not outrank the order. When an occurrence and its prototype each
       hold one, the occurrence's applies. Green is any colour whose green component leads. */
    printf("  refdup-colour: the last reference, green\n");
    expect_green(DL "refdup-colour.prc");
    printf("  refdup-colour-flag: green\n");
    expect_green(DL "refdup-colour-flag.prc");
    printf("  refdup-flag-first: green, the flag on the first does not outrank the order\n");
    expect_green(DL "refdup-flag-first.prc");
    printf("  refdup-remove: the last reference has Removed, the cube is hidden\n");
    PRC_ASSERT_EQ(item_visible(DL "refdup-remove.prc", "subject"), 0);
    printf("  refdup-remove-rev: the last reference has no Removed, the cube is drawn\n");
    PRC_ASSERT_EQ(item_visible(DL "refdup-remove-rev.prc", "subject"), 1);
    printf("  refdup-lcs: system B, the last: pad 3\n");
    check_lcs(DL "refdup-lcs.prc");
    printf("  refdup-proto-occonly: blue\n");
    expect(DL "refdup-proto-occonly.prc", "subject", 0.10f, 0.25f, 0.85f);
    printf("  refdup-proto-protoonly: green\n");
    expect_green(DL "refdup-proto-protoonly.prc");
    printf("  refdup-proto: the occurrence's reference beats its prototype's, blue\n");
    expect(DL "refdup-proto.prc", "subject", 0.10f, 0.25f, 0.85f);

    PRC_TEST_END;
}
