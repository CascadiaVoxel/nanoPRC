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


/* pdf_apply_predictor reports a failure of the PNG predictor.

   The call to pdf_png_predictor was followed by a line that set its result to 0, so a predictor that failed
   (a row of no bytes, no rows, or no output) was reported as success and the caller went on with no buffer.

   The test gives it a row width of 0 and an empty input, which are refused before anything is allocated, and
   checks that the call fails and hands back no buffer and no size. It also gives it one valid row and checks
   that the output is right, so that the refusal is not simply a refusal of everything. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_pdf.h"

int
main(void)
{
    prc_context *ctx;
    prc_pdf_decode_params params;
    uint8_t *out;
    uint32_t out_size;
    uint8_t row[5] = { 2, 10, 20, 30, 40 }; /* filter type "up", then four bytes */
    int code;

    PRC_TEST_BEGIN("test_pdf_predictor_failure");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(&params, 0, sizeof(params));
    params.predictor = PRC_PDF_PREDICTOR_PNG_UP;
    params.colors = 1;
    params.bits_per_component = 8;
    params.columns = 4;

    printf("  sub-case: one valid row is decoded\n");
    out = NULL;
    out_size = 0;
    code = pdf_apply_predictor(ctx, row, sizeof(row), &out, &out_size, params);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_NOT_NULL(out);
    PRC_ASSERT_EQ(out_size, 4);
    PRC_ASSERT(out[0] == 10 && out[1] == 20 && out[2] == 30 && out[3] == 40);
    prc_free(ctx, out);

    printf("  sub-case: a row width of 0 is refused\n");
    params.columns = 0;
    out = row; /* anything but NULL, to show that it is cleared */
    out_size = 99;
    code = pdf_apply_predictor(ctx, row, sizeof(row), &out, &out_size, params);
    PRC_ASSERT(code < 0);
    PRC_ASSERT(out == NULL);
    PRC_ASSERT_EQ(out_size, 0);

    printf("  sub-case: an empty input is refused\n");
    params.columns = 4;
    out = row;
    out_size = 99;
    code = pdf_apply_predictor(ctx, row, 0, &out, &out_size, params);
    PRC_ASSERT(code < 0);
    PRC_ASSERT(out == NULL);
    PRC_ASSERT_EQ(out_size, 0);

    prc_release_context(ctx);
    PRC_TEST_END;
}
