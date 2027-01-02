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


/* Reading an entity's attributes must return an error, not write through a null pointer, when the allocation for
   one attribute's key-value array is refused.

   prc_parse_attribute_data allocates the array of attributes, and then one array of key-values for each of them. The
   test after the second allocation looked at the first array, which was fine, and not at the new one, so a refused
   allocation was written through.

   The test builds one attribute holding one key-value, reads it with the Nth allocation failing in turn, and frees
   whatever was made. Run to the end, the read allocates twice and succeeds. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"
#include "prc_parse_common.h"

typedef struct
{
    long armed;     /* 0 = never fail */
    long count;
    int failed;
} fail_state;

static int
should_fail(fail_state *st)
{
    if (st->armed == 0)
        return 0;
    st->count++;
    if (st->count == st->armed)
    {
        st->failed = 1;
        return 1;
    }
    return 0;
}

static void *
hook_malloc(void *opaque, size_t size)
{
    return should_fail((fail_state *)opaque) ? NULL : malloc(size);
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    return should_fail((fail_state *)opaque) ? NULL : realloc(ptr, size);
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
    fail_state st;
    prc_hooks hooks;
    prc_context *ctx;
    long k, finished_at = 0, failures_seen = 0;

    PRC_TEST_BEGIN("attribute data, a refused allocation is reported");

    memset(&st, 0, sizeof(st));
    hooks.opaque = &st;
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    ctx = prc_new_context(&hooks);
    PRC_ASSERT_NOT_NULL(ctx);

    for (k = 1; k < 20 && finished_at == 0; k++)
    {
        prc_bit_write_state w;
        prc_bit_state r;
        prc_attribute_data data;
        int code;

        st.armed = 0;
        PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 64), 0);
        PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 1), 0);                              /* attribute_count */
        PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, PRC_TYPE_MISC_Attribute), 0);        /* tag */
        PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, &w, 1), 0);                                 /* title is a number */
        PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 7), 0);
        PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 1), 0);                              /* number_attributes */
        PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, &w, 1), 0);                                 /* key title is a number */
        PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 8), 0);
        PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, PRC_ATTRIBUTE_TYPE_NONE), 0);        /* no value follows */
        PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);
        prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);

        memset(&data, 0, sizeof(data));
        st.count = 0;
        st.failed = 0;
        st.armed = k;
        code = prc_parse_attribute_data(ctx, &r, &data);
        st.armed = 0;
        if (st.failed)
        {
            PRC_ASSERT(code < 0);
            failures_seen++;
        }
        else
        {
            PRC_ASSERT_EQ(code, 0);
            finished_at = k;
        }

        if (data.attributes != NULL)
        {
            if (data.attributes[0].attributes != NULL)
                prc_free(ctx, data.attributes[0].attributes);
            prc_free(ctx, data.attributes);
        }
        prc_bitwrite_release(ctx, &w);
    }

    printf("  the read allocates %ld times; each of the %ld was failed in turn\n",
        finished_at - 1, failures_seen);
    PRC_ASSERT_EQ(finished_at, 3);
    PRC_ASSERT_EQ(failures_seen, 2);
    prc_release_context(ctx);

    PRC_TEST_END;
}
