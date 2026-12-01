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

/* PRC_DIAG_ABLATE_BYTE_PAD (src/prc_write_ablate.h): the compressed integer
   and indice arrays written with every variable bit length rounded up to whole
   bytes. tests/CMakeLists.txt runs this once with no switch set and, in a build
   with PRC_ENABLE_DIAG_ENV, again with the switch, alone and with the Huffman
   switches. Each run reads back the bit-length table and the values:
   - an integer array of 0, small positive and negative values, and values
     needing 9, 11, 17, 22 and 24 bits keeps its values, and its lengths are
     the unpadded ones without the switch and the next multiple of 8 with it
     (a 22-bit length is first widened to 23, as always, then padded to 24);
   - an indice array whose steps need the same spread of lengths keeps its
     values, with every running length a multiple of 8 under the switch;
   - an indice array whose first index needs 27 bits keeps that length
     unpadded (the first length must stay within 0-31) and pads the rest. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_api.h"
#include "prc_bit.h"

static int
switch_on(const char *name)
{
#if PRC_ENABLE_DIAG_ENV
    return getenv(name) != NULL;
#else
    (void)name;
    return 0;
#endif
}

/* The bit-length table at the start of r, as the reader stores it: absolute
   lengths for an integer array; for an indice array, the first absolute and
   the rest as signed steps, turned here into running lengths. */
static uint32_t
read_lengths(prc_context *ctx, const prc_bit_write_state *w, int indice, int32_t *lengths, uint32_t max)
{
    prc_bit_state r;
    uint8_t *table;
    uint32_t size = 0, k;
    int32_t running = 0;

    prc_init_bit_state(ctx, &r, w->buf, w->byte_pos);
    table = prc_bitread_character_array(ctx, &r, &size, 6, 1, 0);
    PRC_ASSERT_NOT_NULL(table);
    PRC_ASSERT(size <= max);
    for (k = 0; k < size; k++)
    {
        int32_t v = table[k];

        if (indice && k > 0)
        {
            if (v >= 32)
                v = (int8_t)(table[k] | 0xC0);
            running += v;
        }
        else
            running = v;
        lengths[k] = running;
    }
    prc_free(ctx, table);
    return size;
}

static void
test_integer_array(prc_context *ctx, int pad)
{
    static const int32_t data[10] = { 0, 1, -1, 5, -7, 100, -300, 20000, 600000, 3000000 };
    static const int32_t plain_len[10] = { 2, 2, 2, 5, 5, 9, 11, 17, 23, 24 };
    static const int32_t padded_len[10] = { 8, 8, 8, 8, 8, 16, 16, 24, 24, 24 };
    prc_bit_write_state w;
    prc_bit_state r;
    int32_t lengths[10];
    uint32_t *out;
    uint32_t out_size = 0, k;

    printf("  sub-case: integer array, %s\n", pad ? "padded" : "not padded");
    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 64), 0);
    PRC_ASSERT_EQ(prc_bitwrite_compressed_integer_array(ctx, &w, data, 10), 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);

    PRC_ASSERT_EQ(read_lengths(ctx, &w, 0, lengths, 10), 10);
    for (k = 0; k < 10; k++)
        PRC_ASSERT_EQ(lengths[k], pad ? padded_len[k] : plain_len[k]);

    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    out = prc_bitread_compressed_integer_array(ctx, &r, &out_size);
    PRC_ASSERT_NOT_NULL(out);
    PRC_ASSERT_EQ(out_size, 10);
    for (k = 0; k < 10; k++)
        PRC_ASSERT_EQ((int32_t)out[k], data[k]);
    prc_free(ctx, out);
    prc_bitwrite_release(ctx, &w);
}

static void
test_indice_array(prc_context *ctx, int pad, const int32_t *data, uint32_t n, const int32_t *want_len,
    const char *what)
{
    prc_bit_write_state w;
    prc_bit_state r;
    int32_t lengths[16];
    int32_t *out;
    uint32_t out_size = 0, k;

    printf("  sub-case: indice array, %s, %s\n", what, pad ? "padded" : "not padded");
    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 64), 0);
    PRC_ASSERT_EQ(prc_bitwrite_compressed_indice_array(ctx, &w, data, n, 1, 0), 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);

    PRC_ASSERT_EQ(read_lengths(ctx, &w, 1, lengths, 16), n);
    for (k = 0; k < n; k++)
        PRC_ASSERT_EQ(lengths[k], want_len[k]);

    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    out = prc_bitread_compressed_indice_array(ctx, &r, &out_size, 1, 0);
    PRC_ASSERT_NOT_NULL(out);
    PRC_ASSERT_EQ(out_size, n);
    for (k = 0; k < n; k++)
        PRC_ASSERT_EQ(out[k], data[k]);
    prc_free(ctx, out);
    prc_bitwrite_release(ctx, &w);
}

int
main(void)
{
    /* first index 3 (4 bits), then steps of +100, -300, +20000, -1, 0 and
       +3000000 (9, 11, 17, 2, 2 and 24 bits) */
    static const int32_t steps[7] = { 3, 103, -197, 19803, 19802, 19802, 3019802 };
    static const int32_t steps_plain[7] = { 4, 9, 11, 17, 2, 2, 24 };
    static const int32_t steps_padded[7] = { 8, 16, 16, 24, 8, 8, 24 };
    /* first index 2^25 needs 27 bits; padded it would be 32, past 31 */
    static const int32_t wide[2] = { 33554432, 33554433 };
    static const int32_t wide_plain[2] = { 27, 2 };
    static const int32_t wide_padded[2] = { 27, 8 };
    prc_context *ctx;
    int pad = switch_on("PRC_DIAG_ABLATE_BYTE_PAD");

    PRC_TEST_BEGIN("write_byte_pad");
    printf("  PRC_DIAG_ABLATE_BYTE_PAD %s\n", pad ? "on" : "off");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    test_integer_array(ctx, pad);
    test_indice_array(ctx, pad, steps, 7, pad ? steps_padded : steps_plain, "steps of 2 to 24 bits");
    test_indice_array(ctx, pad, wide, 2, pad ? wide_padded : wide_plain, "a first index of 27 bits");

    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    PRC_TEST_END;
}
