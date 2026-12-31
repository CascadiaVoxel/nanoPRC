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

/* A pass over a PDF's cross-reference table reads the object each entry names. Entries can name the same
   offset, and the pass used to read (and inflate) the object again for each of them. It now keeps a set of
   the offsets it has handled, and skips an entry whose offset is in it.

   This tests that set on its own: an offset is new the first time and not after, many offsets (more than
   fit without it growing past its first size) are all kept apart, and a set that could not be made reports
   everything as new, so a pass without it runs as before. */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"
#include "prc_pdf.h"

int
main(void)
{
    prc_context *ctx;
    prc_pdf_offset_set set;
    prc_pdf_offset_set none = { NULL, 0 };
    uint32_t k;

    PRC_TEST_BEGIN("test_pdf_offset_set");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    printf("  sub-case: new once, then seen\n");
    pdf_offset_set_init(ctx, &set, 10);
    PRC_ASSERT_NOT_NULL(set.slots);
    PRC_ASSERT_EQ(pdf_offset_set_add(&set, 0), 1);
    PRC_ASSERT_EQ(pdf_offset_set_add(&set, 0), 0);
    PRC_ASSERT_EQ(pdf_offset_set_add(&set, 7), 1);
    PRC_ASSERT_EQ(pdf_offset_set_add(&set, 7), 0);
    PRC_ASSERT_EQ(pdf_offset_set_add(&set, 0), 0);
    pdf_offset_set_free(ctx, &set);
    PRC_ASSERT(set.slots == NULL);

    printf("  sub-case: 100000 offsets spaced 4096 apart are all kept apart\n");
    pdf_offset_set_init(ctx, &set, 100000);
    PRC_ASSERT_NOT_NULL(set.slots);
    for (k = 0; k < 100000; k++)
        PRC_ASSERT_EQ(pdf_offset_set_add(&set, k * 4096u), 1);
    for (k = 0; k < 100000; k++)
        PRC_ASSERT_EQ(pdf_offset_set_add(&set, k * 4096u), 0);
    PRC_ASSERT_EQ(pdf_offset_set_add(&set, 1u), 1);
    pdf_offset_set_free(ctx, &set);

    printf("  sub-case: the largest offset is never held back\n");
    pdf_offset_set_init(ctx, &set, 4);
    PRC_ASSERT_EQ(pdf_offset_set_add(&set, 0xFFFFFFFFu), 1);
    PRC_ASSERT_EQ(pdf_offset_set_add(&set, 0xFFFFFFFFu), 1);
    pdf_offset_set_free(ctx, &set);

    printf("  sub-case: a set that could not be made reports every offset as new\n");
    PRC_ASSERT_EQ(pdf_offset_set_add(&none, 5), 1);
    PRC_ASSERT_EQ(pdf_offset_set_add(&none, 5), 1);
    pdf_offset_set_free(ctx, &none);

    prc_api_release_context(ctx);

    PRC_TEST_END;
}
