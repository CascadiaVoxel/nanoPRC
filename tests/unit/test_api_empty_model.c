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


/* A model with no file structure, or whose last file structure has no tree, has no roots.

   prc_api_helper_model_roots took the last file structure by file_structure_count - 1, which wraps when the count
   is zero, and in the fallback read the last tree without checking it was there. prc_open_contents accepts a file
   whose file structure lists no sections (the header and tree are then left NULL), and prc_api_prep_model_tree is
   the next call a viewer makes.

   The test hands prc_api_prep_model_tree an empty prc_data (no file structure), and one with a single file
   structure that has no tree, and checks that it returns without counting any part or product beyond the model's
   own node. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_context.h"
#include "prc_data.h"

int
main(void)
{
    prc_context *ctx;
    prc_data data;
    prc_filestructure file_struct;
    uint32_t parts = 99, products = 99, markups = 99;
    int code;

    PRC_TEST_BEGIN("test_api_empty_model");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    printf("  sub-case: no file structure at all\n");
    memset(&data, 0, sizeof(data));
    code = prc_api_prep_model_tree(ctx, (prc_api_data)&data, &parts, &products, &markups);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_EQ(parts, 0);
    PRC_ASSERT_EQ(markups, 0);

    printf("  sub-case: one file structure with no tree\n");
    memset(&data, 0, sizeof(data));
    memset(&file_struct, 0, sizeof(file_struct));
    data.file_struct = &file_struct;
    data.file_structure_count = 1;
    parts = markups = 99;
    code = prc_api_prep_model_tree(ctx, (prc_api_data)&data, &parts, &products, &markups);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_EQ(parts, 0);
    PRC_ASSERT_EQ(markups, 0);

    PRC_TEST_END;
}
