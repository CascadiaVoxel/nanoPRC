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


/* A decryption that ends in bad padding frees the cipher context once.

   DecryptFinish frees the cipher context it is given on every way out, including when the last block's padding is
   not valid. Both callers (pdf_decrypt_string and pdf_get_decrypted_stream_data) then freed it again on that
   error. Bad padding is what a wrong key, or damaged data, gives, so it is an ordinary error, not a rare one.

   The test decrypts 48 bytes (a 16-byte start value and two blocks) with an AES-256 key, with an allocator that
   records every block it hands out and notes a block freed twice. The bytes are fixed; the test checks that they
   do give bad padding, and that no block is freed twice. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_pdf.h"

#define MAX_BLOCKS 64

typedef struct
{
    void *block[MAX_BLOCKS];
    int live[MAX_BLOCKS];
    int n;
    int double_frees;
} track_state;

static void *
hook_malloc(void *opaque, size_t size)
{
    track_state *st = (track_state *)opaque;
    void *p = malloc(size);

    if (p != NULL && st->n < MAX_BLOCKS)
    {
        st->block[st->n] = p;
        st->live[st->n] = 1;
        st->n++;
    }
    return p;
}

static void *
hook_realloc(void *opaque, void *ptr, size_t size)
{
    (void)opaque;
    (void)ptr;
    (void)size;
    return NULL;
}

/* The blocks are not really freed, so that a second free can be told from a first */
static void
hook_free(void *opaque, void *ptr)
{
    track_state *st = (track_state *)opaque;
    int i;

    for (i = 0; i < st->n; i++)
    {
        if (st->block[i] == ptr)
        {
            if (!st->live[i])
                st->double_frees++;
            st->live[i] = 0;
            return;
        }
    }
}

int
main(void)
{
    track_state st;
    prc_hooks hooks;
    prc_context *ctx;
    prc_pdf_decrypt_params *params;
    uint8_t data[48];
    uint8_t out[32];
    uint8_t *decrypted = NULL;
    uint32_t decrypted_size = 0;
    uint32_t actual = 0;
    int i, code;

    PRC_TEST_BEGIN("test_pdf_decrypt_finish_free");

    memset(&st, 0, sizeof(st));
    hooks.opaque = &st;
    hooks.malloc = hook_malloc;
    hooks.realloc = hook_realloc;
    hooks.free = hook_free;
    ctx = prc_new_context(&hooks);
    PRC_ASSERT_NOT_NULL(ctx);

    params = (prc_pdf_decrypt_params *)calloc(1, sizeof(*params));
    PRC_ASSERT_NOT_NULL(params);
    params->version = 5;
    params->cipher = PRC_PDF_CIPHER_AES;
    params->key_length = 32;
    for (i = 0; i < 32; i++)
        params->encryption_key[i] = (uint8_t)(i * 7 + 3);
    for (i = 0; i < 48; i++)
        data[i] = (uint8_t)(i * 13 + 5);

    printf("  sub-case: pdf_decrypt_string, last block with bad padding\n");
    st.n = 0;
    st.double_frees = 0;
    code = pdf_decrypt_string(ctx, data, 48, params, 1, 0, &decrypted, &decrypted_size);
    PRC_ASSERT(code < 0);
    PRC_ASSERT_EQ(st.double_frees, 0);

    printf("  sub-case: pdf_get_decrypted_stream_data, last block with bad padding\n");
    st.n = 0;
    st.double_frees = 0;
    code = pdf_get_decrypted_stream_data(ctx, data, 48, params, out, sizeof(out), 1, 0, &actual);
    PRC_ASSERT(code < 0);
    PRC_ASSERT_EQ(st.double_frees, 0);

    free(params);

    PRC_TEST_END;
}
