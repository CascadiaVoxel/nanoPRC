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
/* prc_parse_main_header sized an array of file structure descriptions from the count in the header before it
   looked whether the file was large enough to hold that many. It also accepted any number of them, and let two
   of them start at the same place, so that each was read and kept in full.

   Each file structure takes at least 24 bytes of the file, so a header that declares more file structures than the
   bytes after it can hold made an allocation of the declared count times the size of a description (about 40 GB
   for the largest count) from a file of under a hundred bytes. Such a header is refused now, before anything is
   allocated. More than 4096 file structures (the most in any file of the test corpus is 312), and two that
   start at the same offset, are refused too.

   The test gives a 64-byte buffer that has the header's fixed part and a count of one million file structures, and
   counts the allocations of more than a megabyte that are asked for (the error report makes a small one). Then it
   gives a header of 5000 file structures that fits in its file, a header of two file structures with the same
   offset, and (so that the refusals are known to be the refusals) the same header of two with different offsets,
   which is read. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"

/* Defined in src/prc_parse_main.c, and given in no header */
prc_header *prc_parse_main_header(prc_context *ctx, uint8_t *buff, size_t buff_size);
void prc_release_header(prc_context *ctx, prc_header *header);

static unsigned alloc_count = 0;
static int counting = 0;

static void *
hook_malloc(void *opaque, size_t size)
{
    (void)opaque;
    if (counting && size > 1024u * 1024u)
        alloc_count++;
    if (size > 64u * 1024u * 1024u)
        return NULL;
    return malloc(size);
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    (void)opaque;
    if (counting && size > 1024u * 1024u)
        alloc_count++;
    if (size > 64u * 1024u * 1024u)
        return NULL;
    return realloc(ptr, size);
}

static void
hook_free(void *opaque, void *ptr)
{
    (void)opaque;
    free(ptr);
}

int
main(void)
{
    prc_hooks hooks;
    prc_context *ctx;
    uint8_t buff[64];
    prc_header *header;
    uint32_t count = 1000000u;
    uint8_t *big;
    size_t big_size, k, pos;
    uint8_t two[47 + 2 * 28 + 12];

    PRC_TEST_BEGIN("test_header_file_structure_count");

    memset(&hooks, 0, sizeof(hooks));
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    ctx = prc_new_context(&hooks);
    PRC_ASSERT_NOT_NULL(ctx);

    /* "PRC", then the fixed part (version numbers and two unique ids, all zero), then the count (little endian) */
    memset(buff, 0, sizeof(buff));
    buff[0] = 'P';
    buff[1] = 'R';
    buff[2] = 'C';
    buff[43] = (uint8_t)(count & 0xFFu);
    buff[44] = (uint8_t)((count >> 8) & 0xFFu);
    buff[45] = (uint8_t)((count >> 16) & 0xFFu);
    buff[46] = (uint8_t)((count >> 24) & 0xFFu);

    alloc_count = 0;
    counting = 1;
    header = prc_parse_main_header(ctx, buff, sizeof(buff));
    counting = 0;
    printf("  one million file structures in 64 bytes: header %s, %u large allocations asked for\n",
        header == NULL ? "refused" : "returned", alloc_count);
    PRC_ASSERT(header == NULL);
    PRC_ASSERT_EQ(alloc_count, 0u);

    /* 5000 file structures with no sections, each at its own place in a file that holds them all */
    big_size = 47 + 5000 * 24 + 12;
    big = (uint8_t *)calloc(big_size, 1);
    PRC_ASSERT_NOT_NULL(big);
    memcpy(big, buff, 3);
    big[43] = (uint8_t)(5000u & 0xFFu);
    big[44] = (uint8_t)((5000u >> 8) & 0xFFu);
    header = prc_parse_main_header(ctx, big, big_size);
    printf("  5000 file structures in a file that holds them: header %s\n", header == NULL ? "refused" : "returned");
    PRC_ASSERT(header == NULL);
    free(big);

    /* two file structures of one section each: a control with different offsets, then the same offset */
    for (k = 0; k < 2; k++)
    {
        memset(two, 0, sizeof(two));
        memcpy(two, buff, 3);
        two[43] = 2;
        for (pos = 47, count = 0; count < 2; count++, pos += 28)
        {
            two[pos + 20] = 1;                         /* section_count */
            two[pos + 24] = (uint8_t)(100 + (k == 0 ? count : 0)); /* section_offset[0] */
        }
        header = prc_parse_main_header(ctx, two, sizeof(two));
        printf("  two file structures at %s offsets: header %s\n", k == 0 ? "different" : "the same",
            header == NULL ? "refused" : "returned");
        if (k == 0)
        {
            PRC_ASSERT_NOT_NULL(header);
            prc_release_header(ctx, header);
        }
        else
        {
            PRC_ASSERT(header == NULL);
        }
    }

    prc_release_context(ctx);
    PRC_TEST_END;
}
