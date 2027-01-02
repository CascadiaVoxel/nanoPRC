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


/* User data is a size in bits followed by that many bits, and a size larger than the rest of the section is refused.

   The read skipped its bits one at a time whatever the size said. A size of four billion in a few bytes of section
   read the zeros past the end four billion times over, and said nothing. The globals of a file now end with this read
   (their user data is the last field, and nanoPRC stopped before it), so it has to be bounded.

   The test reads a user data of 40 bits from a stream that holds them, and the marker after, and then one whose size
   is far more than the stream holds. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"
#include "prc_parse_common.h"

#define MARKER 0x5A5A1234u

int
main(void)
{
    prc_context *ctx;
    prc_bit_write_state w;
    prc_bit_state r;
    prc_user_data data;
    int k;

    PRC_TEST_BEGIN("user data, a size larger than the section is refused");
    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* 40 bits of user data, then the marker */
    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 64), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 40), 0);
    for (k = 0; k < 40; k++)
        PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, &w, (uint8_t)(k & 1)), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, MARKER), 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    memset(&data, 0, sizeof(data));
    PRC_ASSERT_EQ(prc_parse_user_data(ctx, &r, &data), 0);
    PRC_ASSERT_EQ(data.stream_size, 40);
    PRC_ASSERT_EQ(prc_bitread_uint32(ctx, &r), MARKER);
    prc_bitwrite_release(ctx, &w);

    /* A size of 4,000,000,000 bits in a section of a few bytes */
    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 64), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 4000000000u), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, MARKER), 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    memset(&data, 0, sizeof(data));
    PRC_ASSERT(prc_parse_user_data(ctx, &r, &data) < 0);
    prc_bitwrite_release(ctx, &w);

    prc_release_context(ctx);
    PRC_TEST_END;
}
