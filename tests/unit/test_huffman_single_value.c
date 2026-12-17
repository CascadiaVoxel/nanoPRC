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

/* A Huffman-compressed array whose elements are all one value. The producers of the prc-db corpus store such an
   array as one table entry, with a code of length 1 and value 1: the tree of the one value is a single leaf, and
   the root of every tree is then merged with a leaf of frequency zero on its
   0-branch, which gives the one leaf the code 1. This test reads the table the writer stores back out of the
   stream, bit by bit as the clause lays it out, and checks that it is that one entry, that each element is the one
   bit 1, and that the reader gets the array back. */

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"

/* bit i of the stream the words make: the least significant bit of the first word is bit 0 */
static uint32_t
stream_bit(const uint32_t *words, size_t i)
{
    return (words[i / 32] >> (i % 32)) & 1u;
}

/* an n-bit field from position *pos, its lowest bit first */
static uint32_t
stream_field(const uint32_t *words, size_t *pos, unsigned n)
{
    uint32_t v = 0;
    unsigned k;

    for (k = 0; k < n; k++)
        v |= stream_bit(words, (*pos)++) << k;
    return v;
}

static void
check_all_equal_array(prc_context *ctx, uint32_t count, uint8_t value, uint8_t num_bits)
{
    uint8_t *data = (uint8_t *)malloc(count);
    uint8_t *out = NULL;
    uint32_t out_size = 0, i, words_count, bits_last, *words;
    prc_bit_write_state w;
    prc_bit_state r;
    size_t pos = 0;
    uint32_t leaves, max_code_length_field, leaf_value, leaf_code_length, leaf_code, number_of_values;

    memset(data, value, count);
    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 16), 0);
    /* no compression flag: with more than 3 known elements the format makes the array Huffman-compressed */
    PRC_ASSERT_EQ(prc_bitwrite_character_array(ctx, &w, data, count, num_bits, 0, count), 0);
    PRC_ASSERT_EQ(w.error, 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);

    /* the container: the number of words, the words, the bits used in the last word */
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    words_count = prc_bitread_uint32(ctx, &r);
    PRC_ASSERT(words_count >= 1);
    words = (uint32_t *)malloc((size_t)words_count * sizeof(uint32_t));
    for (i = 0; i < words_count; i++)
        words[i] = (uint32_t)prc_bitread_uncompressed_uint32(ctx, &r);
    bits_last = prc_bitread_uint32(ctx, &r);
    PRC_ASSERT(bits_last <= 32);

    /* the table: the number of leaves, the width of the code lengths, then each leaf's value, code length and code */
    leaves = stream_field(words, &pos, (unsigned)num_bits + 1);
    max_code_length_field = stream_field(words, &pos, 8);
    PRC_ASSERT_EQ(leaves, 1);                  /* one entry: no leaf for the zero-frequency branch */
    PRC_ASSERT_EQ(max_code_length_field, 1);   /* the bits that the longest length, 1, needs */
    leaf_value = stream_field(words, &pos, num_bits);
    leaf_code_length = stream_field(words, &pos, max_code_length_field);
    PRC_ASSERT_EQ(leaf_value, (uint32_t)value);
    PRC_ASSERT_EQ(leaf_code_length, 1);
    leaf_code = stream_field(words, &pos, leaf_code_length);
    PRC_ASSERT_EQ(leaf_code, 1);

    /* the number of values, then one bit, 1, for each */
    number_of_values = stream_field(words, &pos, 32);
    PRC_ASSERT_EQ(number_of_values, count);
    for (i = 0; i < count; i++)
        PRC_ASSERT_EQ(stream_bit(words, pos++), 1);

    /* and the number of words and of bits in the last word agree with the bits written */
    PRC_ASSERT_EQ(32u * (words_count - 1) + bits_last, (uint32_t)pos);

    /* the reader gets the array back */
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    out = prc_bitread_character_array(ctx, &r, &out_size, num_bits, 0, count);
    PRC_ASSERT_NOT_NULL(out);
    PRC_ASSERT_EQ(out_size, count);
    for (i = 0; i < count; i++)
        PRC_ASSERT_EQ(out[i], value);
    prc_free(ctx, out);

    free(words);
    prc_bitwrite_release(ctx, &w);
    free(data);
}

int
main(void)
{
    prc_context *ctx;

    PRC_TEST_BEGIN("test_huffman_single_value");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* four is the fewest elements with which the format makes the array Huffman-compressed; the value 0 is the one the old padding leaf avoided; 3 is the largest 2-bit value; 6-bit values as in the
       bit-length array of a compressed indice array */
    check_all_equal_array(ctx, 4, 0, 2);
    check_all_equal_array(ctx, 5, 3, 2);
    check_all_equal_array(ctx, 6, 1, 2);
    check_all_equal_array(ctx, 100, 0, 2);
    check_all_equal_array(ctx, 1000, 3, 2);
    check_all_equal_array(ctx, 10, 0, 6);
    check_all_equal_array(ctx, 33, 63, 6);
    /* With 2-bit values the table and the count take 3 + 8 + 2 + 1 + 1 + 32 = 47 bits, so 17 and 49 elements end the
       bits on a word boundary, where the number of bits in the last word is 32 or the word is left out (the
       relation between the words and the bits written holds for both) */
    check_all_equal_array(ctx, 17, 2, 2);
    check_all_equal_array(ctx, 49, 2, 2);

    prc_release_context(ctx);

    PRC_TEST_END;
}
