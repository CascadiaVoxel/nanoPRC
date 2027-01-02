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

/* prc_uncompress inflates a zlib stream into a buffer that it grows as it goes, and used to grow it without
   limit: a deflate stream can expand to about a thousand times its size, so a small stream could ask for
   gigabytes. It now takes a limit, and a stream that inflates to more than it is refused.
   prc_uncompress_limited is the same function with the limit given; prc_uncompress uses
   PRC_MAX_INFLATED_BYTES (1 GiB), which a test cannot reach without a gigabyte of data.

   The test deflates 5000 zero bytes, which is about 30 bytes of stream, and inflates them with limits
   below, at, and above the size. The data is small and ordinary. */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"
#include "prc_data.h"
#include "zlib.h"

#define DATA_SIZE 5000

int
main(void)
{
    prc_context *ctx;
    unsigned char *plain;
    unsigned char packed[256];
    uLongf packed_size = sizeof(packed);
    unsigned char *out;
    int code;
    size_t k;

    PRC_TEST_BEGIN("test_uncompress_output_limit");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);
    plain = (unsigned char *)calloc(DATA_SIZE, 1);
    PRC_ASSERT_NOT_NULL(plain);
    PRC_ASSERT_EQ(compress(packed, &packed_size, plain, DATA_SIZE), Z_OK);
    printf("  %d bytes deflated to %u\n", DATA_SIZE, (unsigned)packed_size);

    printf("  sub-case: a limit well below the size is refused\n");
    out = NULL;
    code = prc_uncompress_limited(ctx, packed, packed_size, &out, 1000);
    PRC_ASSERT(code < 0);
    PRC_ASSERT(out == NULL);

    printf("  sub-case: a limit one below the size is refused\n");
    out = NULL;
    code = prc_uncompress_limited(ctx, packed, packed_size, &out, DATA_SIZE - 1);
    PRC_ASSERT(code < 0);
    PRC_ASSERT(out == NULL);

    printf("  sub-case: a limit above the size gives all of it\n");
    out = NULL;
    code = prc_uncompress_limited(ctx, packed, packed_size, &out, DATA_SIZE + 1);
    PRC_ASSERT_EQ(code, DATA_SIZE);
    PRC_ASSERT_NOT_NULL(out);
    for (k = 0; k < DATA_SIZE; k++)
        PRC_ASSERT_EQ(out[k], 0);
    PRC_ASSERT_EQ(out[DATA_SIZE], 0);
    prc_free(ctx, out);

    printf("  sub-case: prc_uncompress, with its own limit, gives all of it\n");
    out = NULL;
    code = prc_uncompress(ctx, packed, packed_size, &out);
    PRC_ASSERT_EQ(code, DATA_SIZE);
    PRC_ASSERT_NOT_NULL(out);
    prc_free(ctx, out);

    free(plain);
    prc_api_release_context(ctx);

    PRC_TEST_END;
}
