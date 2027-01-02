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
/* The schema of a file structure gives the number of entity schemas, and each entity schema the number of tokens
   it holds. Both counts sized an allocation before anything checked that the section had bits left to hold that
   many, so a section of a few bytes asked for a gigabyte. (The file globals have a count of file ids that was
   sized the same way.) Each count that needs more bits than the section has left is refused now, with a parse
   error and before anything is allocated.

   The test builds the sections with the bit writer and reads them back with prc_parse_file_schema, counting the
   allocations of more than a megabyte that are asked for (the error report makes a small one). The file globals
   are not covered: they come after a tag and a base record that are not worth building here, and the check there
   is the same one. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"

/* Defined in src/prc_parse_file_structure.c, and given in no header */
int prc_parse_file_schema(prc_context *ctx, prc_filestructure *file_struct, prc_bit_state *bit_state);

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

/* Read a schema built from schema_count, then (when entity is set) one entity schema of the given token count */
static int
read_schema(prc_context *ctx, uint32_t schema_count, int entity, uint32_t token_count)
{
    prc_bit_write_state w;
    prc_bit_state r;
    prc_filestructure file_struct;
    unsigned i;
    int code;

    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 64), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, schema_count), 0);
    if (entity)
    {
        PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 1), 0);           /* entity type */
        PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, token_count), 0);
    }
    for (i = 0; i < 16; i++)
        PRC_ASSERT_EQ(prc_bitwrite_uint8(ctx, &w, (uint8_t)(i + 1)), 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);

    memset(&file_struct, 0, sizeof(file_struct));
    alloc_count = 0;
    counting = 1;
    code = prc_parse_file_schema(ctx, &file_struct, &r);
    counting = 0;
    prc_bitwrite_release(ctx, &w);
    return code;
}

int
main(void)
{
    prc_hooks hooks;
    prc_context *ctx;
    int code;

    PRC_TEST_BEGIN("test_schema_counts");

    memset(&hooks, 0, sizeof(hooks));
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    ctx = prc_new_context(&hooks);
    PRC_ASSERT_NOT_NULL(ctx);

    /* a schema count of 16 Mi entity schemas (256 MB of them) in a section of about 20 bytes */
    code = read_schema(ctx, 0x01000000u, 0, 0);
    printf("  16 Mi entity schemas in 20 bytes: code %d, %u large allocations asked for\n", code, alloc_count);
    PRC_ASSERT(code < 0);
    PRC_ASSERT_EQ(alloc_count, 0u);

    /* one entity schema with 256 Mi tokens (1 GB of them) in a section of about 24 bytes */
    code = read_schema(ctx, 1, 1, 0x10000000u);
    printf("  256 Mi tokens in 24 bytes: code %d, %u large allocations asked for\n", code, alloc_count);
    PRC_ASSERT(code < 0);
    PRC_ASSERT_EQ(alloc_count, 0u);

    /* the same schema with a token count the section can hold is read */
    code = read_schema(ctx, 1, 1, 4);
    printf("  four tokens in the same section: code %d\n", code);
    PRC_ASSERT_EQ(code, 0);

    prc_release_context(ctx);
    PRC_TEST_END;
}
