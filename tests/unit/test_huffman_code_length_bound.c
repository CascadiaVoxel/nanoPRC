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

/* The table of a Huffman-compressed array gives each code's length in a field as wide as max_code_length, which is
   at most 32 bits, so the file can name a length up to 4294967295. A code is held in 32 bits, so no length over 32
   can be a code. The reader must refuse such a table before it reads that many bits for the code or sizes the tree
   from the lengths. The tables here are built by hand, a bit at a time as the clause lays them out (the first bit
   is the lowest bit of the first word), and wrapped in the container the reader takes: the number of words, the
   words, and the bits used in the last. */

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"

#define MAX_WORDS 16

typedef struct { uint32_t words[MAX_WORDS]; size_t pos; } packer;

/* put the lowest n bits of v, lowest first */
static void
put_field(packer *p, uint64_t v, unsigned n)
{
    unsigned k;

    for (k = 0; k < n; k++, p->pos++)
        if ((v >> k) & 1u)
            p->words[p->pos / 32] |= (uint32_t)1 << (p->pos % 32);
}

/* a stream of one array: no is_compressed bit (num_known above 3 makes it Huffman), then the container */
static void
make_stream(prc_context *ctx, prc_bit_write_state *w, const packer *p)
{
    uint32_t count = (uint32_t)((p->pos + 31) / 32), i, bits_last = (uint32_t)(p->pos - 32 * (size_t)(count - 1));

    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, w, 64), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, count), 0);
    for (i = 0; i < count; i++)
    {
        PRC_ASSERT_EQ(prc_bitwrite_uint8(ctx, w, (uint8_t)(p->words[i] & 0xFF)), 0);
        PRC_ASSERT_EQ(prc_bitwrite_uint8(ctx, w, (uint8_t)((p->words[i] >> 8) & 0xFF)), 0);
        PRC_ASSERT_EQ(prc_bitwrite_uint8(ctx, w, (uint8_t)((p->words[i] >> 16) & 0xFF)), 0);
        PRC_ASSERT_EQ(prc_bitwrite_uint8(ctx, w, (uint8_t)((p->words[i] >> 24) & 0xFF)), 0);
    }
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, bits_last), 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, w), 0);
}

/* A table of one leaf, value 1 of two bits, whose code is code_length bits of zeros, and one value, whose bits in
   the stream are the same zeros. The width of the length field is 32 bits (max_code_length 32) in every case. */
static void
one_leaf_table(packer *p, uint32_t code_length)
{
    memset(p, 0, sizeof(*p));
    put_field(p, 1, 3);             /* number of leaves, in num_bits + 1 = 3 bits */
    put_field(p, 32, 8);            /* max_code_length */
    put_field(p, 1, 2);             /* the leaf's value */
    put_field(p, code_length, 32);  /* its code length */
    if (code_length <= 33)
    {
        put_field(p, 0, code_length);   /* its code */
        put_field(p, 1, 32);            /* number of values */
        put_field(p, 0, code_length);   /* the one value's bits */
    }
}

static uint8_t *
read_it(prc_context *ctx, const packer *p, uint32_t *size)
{
    prc_bit_write_state w;
    prc_bit_state r;
    uint8_t *out;

    make_stream(ctx, &w, p);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    *size = 0xDEADBEEFu;
    out = prc_bitread_character_array(ctx, &r, size, 2, 0, 10);
    prc_bitwrite_release(ctx, &w);
    return out;
}

int
main(void)
{
    prc_context *ctx;
    packer p;
    uint32_t size;
    uint8_t *out;

    PRC_TEST_BEGIN("test_huffman_code_length_bound");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* a code 32 bits long is the longest the format can hold: read */
    one_leaf_table(&p, 32);
    out = read_it(ctx, &p, &size);
    PRC_ASSERT_NOT_NULL(out);
    PRC_ASSERT_EQ(size, 1);
    PRC_ASSERT_EQ(out[0], 1);
    prc_free(ctx, out);

    /* 33 bits cannot be held: refused, with no data */
    one_leaf_table(&p, 33);
    out = read_it(ctx, &p, &size);
    PRC_ASSERT(out == NULL);

    /* the longest the field can say: refused at once, with nothing read for the code and no tree sized from it */
    one_leaf_table(&p, 0xFFFFFFFFu);
    out = read_it(ctx, &p, &size);
    PRC_ASSERT(out == NULL);

    prc_release_context(ctx);

    PRC_TEST_END;
}
