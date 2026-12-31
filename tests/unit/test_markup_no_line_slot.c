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


/* A markup does not have a line tessellation of its own.

   prc_api_get_number_tessellations counts a tessellation's wire data (the lines of a 3D tessellation, the edges
   of a compressed one) as a line tessellation only for a part. prc_api_initialize_tessellation said that there
   was one whenever the tessellation it was given had wire data, and did not look whether it was reached from a
   part or from a markup. A markup can name any tessellation in the file, so for one that names a tessellation
   with wire data the caller was told there was a line tessellation that had not been counted, and a caller
   that kept its line tessellations in an array of the counted size, and filled the next one when told, wrote
   one past its end. Nothing is said to be there for a markup now.

   The test makes the data of one markup that names a 3D tessellation with one wire index, in memory, and
   initialises it. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_internal_api.h"
#include "prc_api.h"

int
main(void)
{
    prc_context *ctx;
    prc_data *data;
    prc_filestructure *fs;
    prc_tess *tess_array;
    prc_tess_3d *tess_3d;
    prc_api_child_reserve reserve;
    prc_api_product model;
    prc_api_markup markup;
    prc_api_tess api_tess, api_tess_line;
    uint8_t has_line = 7;
    int code;

    PRC_TEST_BEGIN("test_markup_no_line_slot");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    data = (prc_data *)calloc(1, sizeof(prc_data));
    fs = (prc_filestructure *)calloc(1, sizeof(prc_filestructure));
    fs->tessellation = (prc_asm_file_structure_tessellation *)calloc(1, sizeof(prc_asm_file_structure_tessellation));
    tess_array = (prc_tess *)calloc(1, sizeof(prc_tess));
    tess_3d = (prc_tess_3d *)calloc(1, sizeof(prc_tess_3d));
    PRC_ASSERT(data != NULL && fs != NULL && fs->tessellation != NULL && tess_array != NULL && tess_3d != NULL);

    tess_3d->number_of_wire_indices = 1;
    tess_array[0].tess_type = PRC_TYPE_TESS_3D;
    tess_array[0].tess_3d = tess_3d;
    fs->tessellation->tess = tess_array;
    fs->tessellation->tess_count = 1;
    data->file_struct = fs;
    data->file_structure_count = 1;

    /* One markup, and no part, naming tessellation 0 of file 0 */
    data->unique_part_count = 0;
    data->unique_markup_count = 1;
    data->markup_details = (tess_style_file_markup *)calloc(1, sizeof(tess_style_file_markup));
    PRC_ASSERT_NOT_NULL(data->markup_details);
    data->markup_details[0].markup_reserve_index = 0;
    data->markup_details[0].tessellation_index = 0;
    data->markup_details[0].tess_file_index = 0;

    memset(&reserve, 0, sizeof(reserve));
    memset(&markup, 0, sizeof(markup));
    memset(&model, 0, sizeof(model));
    memset(&api_tess, 0, sizeof(api_tess));
    memset(&api_tess_line, 0, sizeof(api_tess_line));
    reserve.num_markups = 1;
    reserve.markups = &markup;
    model.reserved = &reserve;

    code = prc_api_initialize_tessellation(ctx, (prc_api_data)data, &model, 0, &api_tess, &api_tess_line, &has_line);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_EQ(api_tess.type, PRC_API_TESS_3D);
    printf("  a markup that names a tessellation with wire data is said to have a line tessellation: %s\n",
        has_line ? "yes" : "no");
    PRC_ASSERT_EQ(has_line, 0);

    free(data->markup_details);
    free(tess_3d);
    free(tess_array);
    free(fs->tessellation);
    free(fs);
    free(data);
    prc_release_context(ctx);
    PRC_TEST_END;
}
