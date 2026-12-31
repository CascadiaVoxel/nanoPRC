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


/* A file structure can have no tessellation section (and no geometry section), and then has no record for
   either.

   The tessellation record of a file structure was used without looking whether there was one when the
   tessellations were counted and when the data was released, so a file with no tessellation section stopped the
   program on a NULL pointer. A file structure with no record counts as having no tessellations now.

   The test gives the API the data of one file structure with neither record, asks how many tessellations the
   file has (none), and releases the data. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_api.h"

/* Defined in src/prc_api.c, and given in no header */
uint32_t prc_api_get_number_styles_for_tessellation(prc_context *ctx, prc_api_data data_in, uint32_t file_index);

int
main(void)
{
    prc_context *ctx;
    prc_data *data;

    PRC_TEST_BEGIN("test_no_tessellation_section");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    data = (prc_data *)prc_calloc(ctx, 1, sizeof(prc_data));
    PRC_ASSERT_NOT_NULL(data);
    data->file_struct = (prc_filestructure *)prc_calloc(ctx, 1, sizeof(prc_filestructure));
    PRC_ASSERT_NOT_NULL(data->file_struct);
    data->file_structure_count = 1;
    PRC_ASSERT(data->file_struct[0].tessellation == NULL);
    PRC_ASSERT(data->file_struct[0].geometry == NULL);

    printf("  sub-case: the tessellations of a file structure that has no tessellation section are counted\n");
    PRC_ASSERT_EQ(prc_api_get_number_styles_for_tessellation(ctx, (prc_api_data)data, 0), 0u);

    printf("  sub-case: the data of a file structure that has no tessellation section is released\n");
    prc_api_release_data(ctx, (prc_api_data)data, NULL, 0, NULL, 0, NULL, 0, NULL);

    prc_release_context(ctx);
    PRC_TEST_END;
}
