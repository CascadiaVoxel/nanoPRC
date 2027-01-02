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


/* Each Parent_Type token reads one object of the parent type, in place.

   ISO 14739-1 8.3.13 (EPRCSchema_Parent_Type) and the draft pull request 358 of the specification: at the place where
   the token stands, the data of one object of the named type is read, without its type value, by the program the file
   declares for that type. A program with eight tokens reads eight objects. nanoPRC read the parent once, after the whole
   program, however many tokens there were; on the extension of the globals of one public file it stopped at bit 8985
   where the file's own program ends it at bit 9486.

   The programs here are small: type 900 is an unsigned integer and three tokens naming type 901, and type 901 is an
   unsigned integer. Each case writes the integers, then a marker, runs the program and checks that the marker is next,
   which is so only when exactly as many integers were read as the programs hold. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"
#include "prc_schema.h"

#define MARKER 0x5A5A1234u

/* Writes the values then the marker, runs the program of the first schema, and returns the code, with *marker_next set
   when the marker is what the reader sees next */
static int
run(prc_context *ctx, prc_entity_schema *entities, uint32_t count, const uint32_t *values, int n_values,
    int *marker_next)
{
    prc_bit_write_state w;
    prc_bit_state r;
    prc_schema schema;
    int recursion = 0;
    int code, k;

    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 256), 0);
    for (k = 0; k < n_values; k++)
        PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, values[k]), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, MARKER), 0);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);

    schema.schema_count = count;
    schema.entity_schema = entities;
    ctx->internal.schema = &schema;

    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    code = prc_execute_schema(ctx, &r, &entities[0], &recursion);
    *marker_next = (code == 0 && prc_bitread_uint32(ctx, &r) == MARKER);

    ctx->internal.schema = NULL;
    prc_bitwrite_release(ctx, &w);
    return code;
}

int
main(void)
{
    prc_context *ctx;
    prc_entity_schema e[3];
    int marker_next;
    uint32_t v[4] = { 7, 1, 2, 3 };
    unsigned int three[7], at_start[3], nested[3], parent_uint[1], parent_again[2], parent_of_two[4], loop_self[2];

    PRC_TEST_BEGIN("schema, a Parent_Type token reads one parent in place");
    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* 900: UnsignedInteger, then three parents of type 901. 901: UnsignedInteger. Four integers in all. */
    three[0] = EPRCSchema_Data_Unsigned_Integer;
    three[1] = EPRCSchema_Parent_Type; three[2] = 901;
    three[3] = EPRCSchema_Parent_Type; three[4] = 901;
    three[5] = EPRCSchema_Parent_Type; three[6] = 901;
    parent_uint[0] = EPRCSchema_Data_Unsigned_Integer;
    e[0].entity_type = 900; e[0].token_count = 7; e[0].schema_tokens = three;
    e[1].entity_type = 901; e[1].token_count = 1; e[1].schema_tokens = parent_uint;
    PRC_ASSERT_EQ(run(ctx, e, 2, v, 4, &marker_next), 0);
    PRC_ASSERT(marker_next);

    /* A token at the start reads the parent before the object's own fields: still two integers */
    at_start[0] = EPRCSchema_Parent_Type; at_start[1] = 901; at_start[2] = EPRCSchema_Data_Unsigned_Integer;
    e[0].token_count = 3; e[0].schema_tokens = at_start;
    PRC_ASSERT_EQ(run(ctx, e, 2, v, 2, &marker_next), 0);
    PRC_ASSERT(marker_next);

    /* The parent's own program may hold a token: 900 names 901, 901 names 902, 902 is an integer. Two integers. */
    nested[0] = EPRCSchema_Parent_Type; nested[1] = 901; nested[2] = EPRCSchema_Data_Unsigned_Integer;
    parent_of_two[0] = EPRCSchema_Parent_Type; parent_of_two[1] = 902;
    parent_of_two[2] = EPRCSchema_Data_Unsigned_Integer; parent_of_two[3] = EPRCSchema_Data_Unsigned_Integer;
    e[0].token_count = 3; e[0].schema_tokens = nested;
    e[1].token_count = 4; e[1].schema_tokens = parent_of_two;
    e[2].entity_type = 902; e[2].token_count = 1; e[2].schema_tokens = parent_uint;
    PRC_ASSERT_EQ(run(ctx, e, 3, v, 4, &marker_next), 0);
    PRC_ASSERT(marker_next);

    /* A type that names itself is refused, not followed for ever */
    loop_self[0] = EPRCSchema_Parent_Type; loop_self[1] = 900;
    e[0].token_count = 2; e[0].schema_tokens = loop_self;
    PRC_ASSERT(run(ctx, e, 1, v, 1, &marker_next) < 0);

    /* A parent type the file gives no program for is refused */
    parent_again[0] = EPRCSchema_Parent_Type; parent_again[1] = 999;
    e[0].token_count = 2; e[0].schema_tokens = parent_again;
    PRC_ASSERT(run(ctx, e, 1, v, 1, &marker_next) < 0);

    prc_release_context(ctx);
    PRC_TEST_END;
}
