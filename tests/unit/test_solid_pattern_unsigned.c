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


/* A Solid fill pattern stores its material index and colour index as
   UnsignedInteger (the Solid pattern table in the
   spec draft). The reader used to read them as
   a signed Integer, so a stored 128 came back as -128, and 200 as -56: whenever
   the last stored byte has its top bit set. This builds a globals section that
   holds one Solid pattern and checks the stored values come back as written. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"
#include "prc_parse_global.h"

static void
check_solid(prc_context *ctx, uint8_t is_material, uint32_t value)
{
    prc_bit_write_state w;
    prc_bit_state r;
    prc_file_struct_internal_global_data parsed;
    prc_file_structure_header header;
    int code;

    printf("  sub-case: solid pattern, %s index %u\n", is_material ? "material" : "colour", (unsigned)value);

    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 256), 0);
    PRC_ASSERT_EQ(prc_bitwrite_double(ctx, &w, 2000.0), 0);   /* tess_chord */
    PRC_ASSERT_EQ(prc_bitwrite_double(ctx, &w, 40.0), 0);     /* tess_angle */
    PRC_ASSERT_EQ(prc_bitwrite_string(ctx, &w, NULL), 0);     /* default_font_family_name */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* font_keys_count */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* colours */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* pictures */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* textures */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* materials */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* line patterns */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* styles */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 1), 0);        /* fill count */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, PRC_TYPE_GRAPH_SolidPattern), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* attribute_count */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, &w, 1), 0);           /* name.same */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* nonpersistent_id_cad */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* unique_id_cad */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* unique_id */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* biased_next_pattern_index */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, &w, is_material), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, value), 0);    /* the material or colour index */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, &w, 0), 0);        /* reference coordinate systems */
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);

    memset(&parsed, 0, sizeof(parsed));
    memset(&header, 0, sizeof(header));
    prc_init_bit_state(ctx, &r, w.buf, w.byte_pos);
    code = prc_parse_global_data(ctx, &r, &parsed, &header);
    if (code < 0)
        prc_print_error_stack(ctx);
    PRC_ASSERT_EQ(code, 0);

    PRC_ASSERT_EQ(parsed.fill_count, 1);
    PRC_ASSERT_EQ(parsed.fills[0].fill_pattern_type, PRC_TYPE_GRAPH_SolidPattern);
    PRC_ASSERT(parsed.fills[0].solid_pattern != NULL);
    PRC_ASSERT_EQ(parsed.fills[0].solid_pattern->is_material, is_material);
    if (is_material)
    {
        PRC_ASSERT_EQ(parsed.fills[0].solid_pattern->biased_material_index, value);
    }
    else
    {
        PRC_ASSERT_EQ(parsed.fills[0].solid_pattern->biased_color_index, value);
    }

    prc_free(ctx, parsed.fills[0].solid_pattern);
    prc_free(ctx, parsed.fills);
    prc_bitwrite_release(ctx, &w);
}

int
main(void)
{
    prc_context *ctx = prc_new_context(NULL);
    uint32_t values[] = { 1, 127, 128, 200, 255, 300, 40000 };
    size_t k;

    PRC_ASSERT(ctx != NULL);
    for (k = 0; k < sizeof(values) / sizeof(values[0]); k++)
    {
        check_solid(ctx, 0, values[k]);
        check_solid(ctx, 1, values[k]);
    }
    prc_release_context(ctx);
    printf("test_solid_pattern_unsigned: OK\n");
    return 0;
}
