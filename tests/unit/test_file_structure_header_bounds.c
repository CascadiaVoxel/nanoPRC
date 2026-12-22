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
   file, so it can point at bytes that are not a header at all. The header parser then returns NULL, and
   prc_open_contents read min_vers_for_read through that NULL. The file must now be refused. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"

static void
put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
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
    uint8_t tail[64];

    PRC_TEST_BEGIN("a file structure header offset at bytes that are not a header is refused");
    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(tail, 'X', sizeof(tail));
    PRC_ASSERT_EQ(open_crafted(ctx, 87, tail, sizeof(tail)), 0);

    prc_release_context(ctx);
    PRC_TEST_END;
}
