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


/* An entity whose name is "the same as the current name" keeps its own copy of the name (prc_parse_name).

   One long name, followed by many entities that each say "same", costs the length of the name for each of them,
   and an entity that says it costs a bit and a half of the section: a section of a few hundred kilobytes can ask
   for many gigabytes. The copies made in one section are limited to PRC_MAX_SAME_NAME_BYTES (10 MiB) in all, and
   a copy that would go over is refused with PRC_ERROR_PARSE.

   The test sets the current name of a section to 1,000,000 bytes and reads 11 names that say "same": the first
   10 (10,000,010 bytes) are read, the 11th is refused. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"
#include "prc_parse_common.h"

#define NAME_LENGTH 1000000u

int
main(void)
{
    prc_context *ctx;
    prc_bit_state bs;
    prc_name names[11];
    unsigned char *name;
    uint8_t bits[4];
    unsigned k;
    int code = 0;

    PRC_TEST_BEGIN("test_same_name_limit");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);
    name = (unsigned char *)calloc(NAME_LENGTH + 1, 1);
    PRC_ASSERT_NOT_NULL(name);
    memset(name, 'a', NAME_LENGTH);

    memset(bits, 0xFF, sizeof(bits));    /* every bit 1: each name is "same" */
    memset(names, 0, sizeof(names));
    prc_init_bit_state(ctx, &bs, bits, sizeof(bits));
    bs.curr_name = name;
    bs.curr_name_size = NAME_LENGTH;

    for (k = 0; k < 11; k++)
    {
        code = prc_parse_name(ctx, &bs, &names[k]);
        if (code < 0)
            break;
    }
    printf("  the copies stopped at name %u of 11, code %d\n", k, code);
    PRC_ASSERT_EQ(k, 10u);
    PRC_ASSERT_EQ(code, PRC_ERROR_PARSE);

    for (k = 0; k < 10; k++)
        prc_free(ctx, names[k].name.string);
    free(name);
    prc_release_context(ctx);
    PRC_TEST_END;
}
