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


/* The classic xref table of a PDF (ISO 32000-1, 7.5.4 "Cross-Reference Table"): a subsection header
   "first count", then count entries of 20 bytes each.

   The reader sized its array of entries from the counts in the headers, added up in 32 bits and
   believed, and then wrote entries into it with no check against that size. It also walked a count
   near the largest 32-bit number one line at a time. A count is now refused when the table cannot hold
   that many entries, and every entry written is checked against the array.

   Each case hands pdf_parse_xref a small table in a buffer of exactly its own size:

     three entries                              read, with the offsets as written
     a count of 4294967295                      refused, at once
     two counts of 3000000000                   refused (their sum does not fit in 32 bits)
     a count of 5 over a table of 2 entries     refused */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_pdf.h"

/* Run pdf_parse_xref over a copy of text, whose xref table starts at the first "xref". Returns its code;
   *num_objects and *second_offset are filled when it succeeds. */
static int
parse_table(prc_context *ctx, const char *text, uint32_t *num_objects, uint32_t *second_offset)
{
    size_t size = strlen(text);
    uint8_t *buf = (uint8_t *)malloc(size);
    prc_pdf_head_xref head;
    prc_pdf_uncompressed_object_stream_list streams;
    prc_pdf_decrypt_params decrypt;
    uint32_t xref_offset = (uint32_t)(strstr(text, "xref") - text);
    uint8_t encrypted = 0;
    int code;

    PRC_ASSERT_NOT_NULL(buf);
    memcpy(buf, text, size);
    memset(&head, 0, sizeof(head));
    memset(&streams, 0, sizeof(streams));
    memset(&decrypt, 0, sizeof(decrypt));
    code = pdf_parse_xref(ctx, buf, (uint32_t)size, &head, &streams, &xref_offset, &encrypted, &decrypt);
    if (code >= 0)
    {
        *num_objects = head.num_objects;
        *second_offset = head.num_objects > 1 ? head.xref_objects[1].byte_offset : 0;
        prc_free(ctx, head.xref_objects);
    }
    free(buf);
    return code;
}

#define TRAILER "trailer\n<</Size 3>>\nstartxref\n9\n%%EOF\n"
#define ENTRY_FREE "0000000000 65535 f \n"
#define ENTRY_A    "0000000017 00000 n \n"
#define ENTRY_B    "0000000081 00000 n \n"

int
main(void)
{
    prc_context *ctx;
    uint32_t num_objects = 0, second = 0;

    PRC_TEST_BEGIN("pdf xref table: counts are bounded by the table");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    printf("  sub-case: three entries are read\n");
    PRC_ASSERT_EQ(parse_table(ctx, "%PDF-1.4\nxref\n0 3\n" ENTRY_FREE ENTRY_A ENTRY_B TRAILER, &num_objects, &second), 0);
    PRC_ASSERT_EQ(num_objects, 3);
    PRC_ASSERT_EQ(second, 17);

    printf("  sub-case: a count of 4294967295 is refused\n");
    PRC_ASSERT(parse_table(ctx, "%PDF-1.4\nxref\n0 4294967295\n" ENTRY_FREE ENTRY_A TRAILER, &num_objects, &second) < 0);

    printf("  sub-case: two counts of 3000000000 are refused\n");
    PRC_ASSERT(parse_table(ctx, "%PDF-1.4\nxref\n0 3000000000\n" ENTRY_FREE "3000000000 3000000000\n" ENTRY_A TRAILER,
        &num_objects, &second) < 0);

    printf("  sub-case: a count of 5 over a table of 2 entries is refused\n");
    PRC_ASSERT(parse_table(ctx, "%PDF-1.4\nxref\n0 5\n" ENTRY_FREE ENTRY_A TRAILER, &num_objects, &second) < 0);

    prc_release_context(ctx);
    PRC_TEST_END;
}
