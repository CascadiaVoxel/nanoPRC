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

/* The main header holds an offset to each file structure's header. The offset is checked only to lie inside the
   file, so it can point at bytes that are not a header at all, or at a header the file ends in the middle of.
   Two faults followed:

   - an offset at non-header bytes made the parser return NULL, and prc_open_contents read min_vers_for_read
     through that NULL;
   - the header parser read its fixed fields, its embedded-block count and each block's length from the file
     with no bound, so a short or lying header read past the buffer, and a large count or length sized an
     allocation or a copy.

   Each must now be refused, and a well-formed header still parsed. The direct cases use an allocation of exactly
   the header's size, so a read past the last byte is a read past an allocation. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_context.h"
#include "prc_data.h"

/* Not declared in a header: the reader's one caller is prc_open_contents. */
prc_file_structure_header *prc_parse_filestruct_header(prc_context *ctx, uint8_t *buff, size_t avail);

#define FIXED_BYTES 47u   /* signature, two versions, two unique ids, file_count */

static void
put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

/* Parse a header held in an allocation of exactly len bytes. */
static prc_file_structure_header *
parse_exact(prc_context *ctx, const uint8_t *bytes, size_t len)
{
    uint8_t *copy = (uint8_t *)malloc(len);
    prc_file_structure_header *header;

    memcpy(copy, bytes, len);
    header = prc_parse_filestruct_header(ctx, copy, len);
    free(copy);
    return header;
}

/* A header with the fixed fields and the given file_count, followed by tail_len bytes of tail. */
static size_t
build_header(uint8_t *out, uint32_t file_count, const uint8_t *tail, size_t tail_len)
{
    memset(out, 0, FIXED_BYTES);
    memcpy(out, "PRC", 3);
    put32(out + 43, file_count);
    if (tail_len > 0)
        memcpy(out + FIXED_BYTES, tail, tail_len);
    return FIXED_BYTES + tail_len;
}

static void
release(prc_context *ctx, prc_file_structure_header *header)
{
    uint32_t k;

    for (k = 0; header->files != NULL && k < header->file_count; k++)
        prc_free(ctx, header->files[k].block);
    prc_free(ctx, header->files);
    prc_free(ctx, header);
}

/* A whole file whose one file structure header sits at the offset given, over the bytes given. The main header is
   87 bytes: the fixed part (47), one file structure entry with one section offset (24 + 4), and the trailing
   start, end and file_count (12). */
static int
open_crafted(prc_context *ctx, uint32_t header_offset, const uint8_t *tail, size_t tail_len)
{
    const char *name = "test_file_structure_header_bounds.tmp";
    uint8_t file[512];
    size_t len = 87;
    FILE *fid;
    prc_data *data;

    memset(file, 0, sizeof(file));
    memcpy(file, "PRC", 3);
    put32(file + 43, 1);           /* filestructure_count */
    put32(file + 47 + 20, 1);      /* section_count */
    put32(file + 71, header_offset);
    memcpy(file + len, tail, tail_len);
    len += tail_len;

    fid = fopen(name, "wb");
    PRC_ASSERT_NOT_NULL(fid);
    PRC_ASSERT_EQ(fwrite(file, 1, len, fid), len);
    fclose(fid);

    data = prc_open_contents(ctx, name);
    remove(name);
    if (data != NULL)
    {
        prc_release_data(ctx, data);
        return 1;
    }
    return 0;
}

int
main(void)
{
    prc_context *ctx;
    uint8_t buf[256];
    uint8_t tail[64];
    size_t len;
    prc_file_structure_header *header;

    PRC_TEST_BEGIN("file structure header read stays inside the file");
    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    printf("  sub-case: a well-formed header with one embedded block parses\n");
    {
        put32(tail, 4);
        memcpy(tail + 4, "ABCD", 4);
        len = build_header(buf, 1, tail, 8);
        header = parse_exact(ctx, buf, len);
        PRC_ASSERT_NOT_NULL(header);
        PRC_ASSERT_EQ(header->file_count, 1);
        PRC_ASSERT_EQ(header->files[0].block_size, 4);
        PRC_ASSERT(memcmp(header->files[0].block, "ABCD", 4) == 0);
        release(ctx, header);
    }

    printf("  sub-case: a header with no embedded blocks parses at exactly its own size\n");
    {
        len = build_header(buf, 0, NULL, 0);
        header = parse_exact(ctx, buf, len);
        PRC_ASSERT_NOT_NULL(header);
        release(ctx, header);
    }

    printf("  sub-case: a file that ends inside the fixed fields is refused\n");
    {
        len = build_header(buf, 0, NULL, 0);
        PRC_ASSERT_NULL(parse_exact(ctx, buf, len - 1));
        PRC_ASSERT_NULL(parse_exact(ctx, buf, 13));
        PRC_ASSERT_NULL(parse_exact(ctx, buf, 3));
    }

    printf("  sub-case: a block count the file cannot hold is refused\n");
    {
        len = build_header(buf, 1000, NULL, 0);
        PRC_ASSERT_NULL(parse_exact(ctx, buf, len));
        len = build_header(buf, 0xFFFFFFFFu, NULL, 0);
        PRC_ASSERT_NULL(parse_exact(ctx, buf, len));
        /* Two blocks declared, room for only one length field. */
        put32(tail, 0);
        len = build_header(buf, 2, tail, 4);
        PRC_ASSERT_NULL(parse_exact(ctx, buf, len));
    }

    printf("  sub-case: a block length past the end of the file is refused\n");
    {
        put32(tail, 0x7FFFFFFFu);
        len = build_header(buf, 1, tail, 8);
        PRC_ASSERT_NULL(parse_exact(ctx, buf, len));
        put32(tail, 5);               /* one byte more than is there */
        memcpy(tail + 4, "ABCD", 4);
        len = build_header(buf, 1, tail, 8);
        PRC_ASSERT_NULL(parse_exact(ctx, buf, len));
    }

    printf("  sub-case: a failure after an earlier block was allocated frees it\n");
    {
        /* Block 0 is good (allocated); block 1 claims more than remains. The leak check at the end covers it. */
        put32(tail, 4);
        memcpy(tail + 4, "ABCD", 4);
        put32(tail + 8, 100);
        len = build_header(buf, 2, tail, 12);
        PRC_ASSERT_NULL(parse_exact(ctx, buf, len));
    }

    printf("  sub-case: a header offset that lands on bytes that are not a header is refused, not dereferenced\n");
    {
        memset(tail, 'X', sizeof(tail));
        PRC_ASSERT_EQ(open_crafted(ctx, 87, tail, sizeof(tail)), 0);
    }

    printf("  sub-case: a header offset that lands near the end of the file is refused\n");
    {
        memcpy(tail, "PRC", 3);
        memset(tail + 3, 0, 10);
        PRC_ASSERT_EQ(open_crafted(ctx, 87, tail, 13), 0);
    }

    /* In a PRC_ENABLE_DEBUG_MEMORY build this reports any allocation the cases above left unfreed; otherwise it
       returns 0 and the leak half of the failure sub-cases is not checked. */
    PRC_ASSERT_EQ(prc_api_release_context(ctx), 0);
    PRC_TEST_END;
}
