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

/* The context keeps the schema of the file section being read, and releasing the data of a file structure
   frees it.

   prc_release_file_struct_schema freed the schema but left the context's pointer to it set, so the context was
   left holding a pointer to freed memory: the next section parsed with the context frees "the prior schema" it
   finds there (prc_parse_file_schema), and prc_release_header frees it again. The pointer is cleared now.

   The test gives a context a schema, and a data structure with one file structure and no header (so that only
   the file structure's own release can free the schema), releases it, and checks that the context no longer
   holds the schema. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"

int
main(void)
{
    prc_context *ctx;
    prc_data *data;
    prc_schema *schema;

    PRC_TEST_BEGIN("test_schema_release");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    schema = (prc_schema *)prc_calloc(ctx, 1, sizeof(prc_schema));
    PRC_ASSERT_NOT_NULL(schema);
    ctx->internal.schema = schema;

    data = (prc_data *)prc_calloc(ctx, 1, sizeof(prc_data));
    PRC_ASSERT_NOT_NULL(data);
    data->file_struct = (prc_filestructure *)prc_calloc(ctx, 1, sizeof(prc_filestructure));
    PRC_ASSERT_NOT_NULL(data->file_struct);
    data->file_structure_count = 1;

    prc_release_data(ctx, data);

    printf("  the context holds the schema after it is released: %s\n", ctx->internal.schema != NULL ? "yes" : "no");
    PRC_ASSERT(ctx->internal.schema == NULL);

    prc_release_context(ctx);
    PRC_TEST_END;
}
