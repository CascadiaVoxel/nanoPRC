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

/* The mkpstipple files made by Datalogics for the TWG on 10 December 2026 (tests/fixtures/datalogics, with their
   README). In each the markup (MKP_Markup entities, each with its own TESS_Markup) is held by the slab's
   PartDefinition and not by a product occurrence. nanoPRC read it but gave the API none: the model tree counted
   and built the markup of product occurrences only, so these files gave 0 markups and no line tessellation.
   Each file must now give a 3D PMI node, with the number of markups below, and each markup must name a
   tessellation. */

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

/* The markups of every 3D PMI node in the tree, and whether each has a tessellation */
static void
count_markups(const prc_api_product *node, uint32_t *markups, uint32_t *with_tess)
{
    size_t i;

    if (node->type == PRC_API_NODE_MARKUP)
    {
        for (i = 0; i < node->num_markups; i++)
        {
            (*markups)++;
            if (node->markup[i].biased_tess_index != 0)
                (*with_tess)++;
        }
    }
    for (i = 0; i < node->num_children; i++)
        count_markups(&node->children[i], markups, with_tess);
}

static void
check(const char *file, uint32_t expected)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_api_data data;
    prc_api_product *tree = NULL;
    uint32_t np = 0, npr = 0, nm = 0, markups = 0, with_tess = 0;
    char path[1024];

    PRC_ASSERT_NOT_NULL(ctx);
    snprintf(path, sizeof(path), "%s%s", DL, file);
    data = prc_api_open_contents(ctx, path);
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT(prc_api_prep_model_tree(ctx, data, &np, &npr, &nm) >= 0);
    PRC_ASSERT_EQ(nm, expected);
    PRC_ASSERT(prc_api_create_model_tree(ctx, data, &tree, np, npr, nm) >= 0);
    count_markups(tree, &markups, &with_tess);
    PRC_ASSERT_EQ(markups, expected);
    PRC_ASSERT_EQ(with_tess, expected);
    /* the process ends here; the context is not released one by one */
}

int
main(void)
{
    PRC_TEST_BEGIN("Datalogics mkpstipple files: markup held by a part definition");

    printf("  mkpgate-bare: no markup, as in Acrobat (no MKP_AnnotationItem names it)\n");
    check("mkpgate-bare.prc", 0);
    printf("  mkpgate-annot: one markup\n");
    check("mkpgate-annot.prc", 1);
    printf("  mkpstip-control, -entity, -table: one markup\n");
    check("mkpstip-control.prc", 1);
    check("mkpstip-entity.prc", 1);
    check("mkpstip-table.prc", 1);
    printf("  mkpstip-r5-index, -r5-nopat: six markups\n");
    check("mkpstip-r5-index.prc", 6);
    check("mkpstip-r5-nopat.prc", 6);
    printf("  mkpstip-r6-seglen: two markups\n");
    check("mkpstip-r6-seglen.prc", 2);

    PRC_TEST_END;
}
