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
/* A file can have no file structures at all, and then has no model.

   prc_api_create_model_tree took the last file structure as the number of file structures minus one, which wraps
   to 0xFFFFFFFF when there are none, and read the model from that index. It now refuses such a file with a
   parser error. (prc_api_model_roots already made the same check.)

   The test gives the API the data of a file with no file structures, and asks for the model tree. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_api.h"

int
main(void)
{
    prc_context *ctx;
    prc_data *data;
    prc_api_product *tree = NULL;
    int code;

    PRC_TEST_BEGIN("test_model_tree_no_files");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    data = (prc_data *)prc_calloc(ctx, 1, sizeof(prc_data));
    PRC_ASSERT_NOT_NULL(data);
    PRC_ASSERT_EQ(data->file_structure_count, 0u);

    printf("  sub-case: a model tree is asked for from a file with no file structures\n");
    code = prc_api_create_model_tree(ctx, (prc_api_data)data, &tree, 1, 1, 0);
    PRC_ASSERT(code < 0);
    PRC_ASSERT(tree == NULL);

    prc_free(ctx, data);
    prc_release_context(ctx);
    PRC_TEST_END;
}
