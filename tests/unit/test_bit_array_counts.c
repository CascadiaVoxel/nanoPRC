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

/* The counts that size the arrays of a compressed tessellation come from the file. A count that needs more bits than
   the stream has left must be refused before it sizes an allocation or a read loop, and a read that fails must
   report a size of zero, not leave the caller's size as it was. Streams are built with the writer and read back
   with the readers. The sizes are large enough to be refused on the bits left alone, and small enough that code
   without the check does what it was asked: it allocates and reads a hundred megabytes of nothing. */

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"

#define POISON 0xDEADBEEFu

static void
put_bytes(prc_context *ctx, prc_bit_write_state *w, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; i++)
        PRC_ASSERT_EQ(prc_bitwrite_uint8(ctx, w, (uint8_t)(i + 1)), 0);
}

/* has_comp_bit, the is_compressed bit (when asked), the count, then n bytes */
static void
start_stream(prc_context *ctx, prc_bit_write_state *w, int compressed_bit_present, uint32_t is_compressed,
    uint32_t count, unsigned bytes)
{
    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, w, 64), 0);
    if (compressed_bit_present)
        PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, (uint8_t)is_compressed), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, count), 0);
    put_bytes(ctx, w, bytes);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, w), 0);
}

int
main(void)
{
    prc_context *ctx;
    prc_bit_write_state w;
    prc_bit_state r;
    uint32_t size;
    uint8_t *bytes;
    int32_t *shorts, *indices;
    uint32_t *ints;

    PRC_TEST_BEGIN("test_bit_array_counts");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* an uncompressed character array that claims 128 MiB with a few bytes behind it */
    start_stream(ctx, &w, 1, 0, 0x08000000u, 16);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    bytes = prc_bitread_character_array(ctx, &r, &size, 8, 1, 0);
    PRC_ASSERT(bytes == NULL);
    PRC_ASSERT_EQ(size, 0);
    prc_bitwrite_release(ctx, &w);

    /* an uncompressed short array that claims 64 Mi elements, 128 MiB of bytes */
    start_stream(ctx, &w, 1, 0, 0x04000000u, 16);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    shorts = prc_bitread_short_array(ctx, &r, &size, 1, 16);
    PRC_ASSERT(shorts == NULL);
    PRC_ASSERT_EQ(size, 0);
    prc_bitwrite_release(ctx, &w);

    /* the same claims made through the arrays that are built on the character array */
    start_stream(ctx, &w, 1, 0, 0x08000000u, 16);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    ints = prc_bitread_compressed_integer_array(ctx, &r, &size);
    PRC_ASSERT(ints == NULL);
    PRC_ASSERT_EQ(size, 0);
    prc_bitwrite_release(ctx, &w);

    start_stream(ctx, &w, 1, 0, 0x08000000u, 16);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    indices = prc_bitread_compressed_indice_array(ctx, &r, &size, 1, 0);
    PRC_ASSERT(indices == NULL);
    PRC_ASSERT_EQ(size, 0);
    prc_bitwrite_release(ctx, &w);

    /* a Huffman-compressed array whose table cannot be backed: the decoder gives up, and the size must read zero */
    start_stream(ctx, &w, 1, 1, 1000, 8);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    bytes = prc_bitread_character_array(ctx, &r, &size, 8, 1, 0);
    PRC_ASSERT(bytes == NULL);
    PRC_ASSERT_EQ(size, 0);
    prc_bitwrite_release(ctx, &w);

    start_stream(ctx, &w, 1, 1, 1000, 8);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    ints = prc_bitread_compressed_integer_array(ctx, &r, &size);
    PRC_ASSERT(ints == NULL);
    PRC_ASSERT_EQ(size, 0);
    prc_bitwrite_release(ctx, &w);

    start_stream(ctx, &w, 1, 1, 1000, 8);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    indices = prc_bitread_compressed_indice_array(ctx, &r, &size, 1, 0);
    PRC_ASSERT(indices == NULL);
    PRC_ASSERT_EQ(size, 0);
    prc_bitwrite_release(ctx, &w);

    /* arrays that fit are read as before: the count is exactly the bytes there are */
    start_stream(ctx, &w, 1, 0, 5, 5);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    bytes = prc_bitread_character_array(ctx, &r, &size, 8, 1, 0);
    PRC_ASSERT_NOT_NULL(bytes);
    PRC_ASSERT_EQ(size, 5);
    PRC_ASSERT_EQ(bytes[0], 1);
    PRC_ASSERT_EQ(bytes[4], 5);
    prc_free(ctx, bytes);
    prc_bitwrite_release(ctx, &w);

    /* and one byte more than there are is refused: five bytes follow and the count says six */
    start_stream(ctx, &w, 1, 0, 6, 5);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    bytes = prc_bitread_character_array(ctx, &r, &size, 8, 1, 0);
    PRC_ASSERT(bytes == NULL);
    PRC_ASSERT_EQ(size, 0);
    prc_bitwrite_release(ctx, &w);

    /* a short array of three elements: six bytes */
    start_stream(ctx, &w, 1, 0, 3, 6);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    shorts = prc_bitread_short_array(ctx, &r, &size, 1, 16);
    PRC_ASSERT_NOT_NULL(shorts);
    PRC_ASSERT_EQ(size, 3);
    PRC_ASSERT_EQ(shorts[0], 1 + (2 << 8));
    PRC_ASSERT_EQ(shorts[2], 5 + (6 << 8));
    prc_free(ctx, shorts);
    prc_bitwrite_release(ctx, &w);

    /* one element more than there are bytes for */
    start_stream(ctx, &w, 1, 0, 4, 6);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    size = POISON;
    shorts = prc_bitread_short_array(ctx, &r, &size, 1, 16);
    PRC_ASSERT(shorts == NULL);
    PRC_ASSERT_EQ(size, 0);
    prc_bitwrite_release(ctx, &w);

    prc_release_context(ctx);

    PRC_TEST_END;
}
