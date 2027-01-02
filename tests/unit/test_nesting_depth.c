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

/* A curve, a surface, a piece of topology and a mathematical function can each hold more of the same, so a file can
   nest them as deep as it has bytes for, and every level is stack. The parser now counts the depth in the context
   (nano_brep_parse_depth for curves, surfaces and topology, which call one another; math_fct_parse_depth for the
   mathematical functions) and refuses a file that nests 64 deep.

   The test does not build a file nested 64 deep. It writes one small, ordinary entry, and sets the context's count
   to what it would be inside a deep nesting, then checks where the parser refuses it:

   - topology: a body holding a WireEdge stored here, whose curve is a reference. Reading it takes two levels: the
     topology pointer of the wire, then the curve pointer of the edge. With a count of 62 both are inside the limit
     (the check is made on entry, before the count is raised); with 63 the curve pointer is the second to arrive at
     64 and is refused; with 64 the topology pointer itself is refused.
   - mathematical functions: the refusal is made before the tag is read, so the read position does not move. Below
     the limit the tag is read.

   After every call the count must be back where it was set, whether the call succeeded or not. */

#include <stdlib.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_bit.h"
#include "prc_parse_common.h"
#include "prc_parse_extra_geometry.h"

#define LIMIT 64u

/* A FileStructureExactGeometry of one context with one body: a SingleWireBody whose wire is a WireEdge stored here,
   with its curve named by identifier 1 */
static void
write_one_body(prc_context *ctx, prc_bit_write_state *w)
{
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, 1), 0);                      /* one topological context */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, PRC_TYPE_TOPO_Context), 0);
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, 0), 0);                      /* no attributes */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 1), 0);                         /* same name */
    PRC_ASSERT_EQ(prc_bitwrite_uint8(ctx, w, 0), 0);                       /* behavior */
    PRC_ASSERT_EQ(prc_bitwrite_double(ctx, w, 0.0), 0);                    /* granularity */
    PRC_ASSERT_EQ(prc_bitwrite_double(ctx, w, 0.001), 0);                  /* tolerance */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 0), 0);                         /* no face thickness */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 0), 0);                         /* no scale */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, 1), 0);                      /* one body */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, PRC_TYPE_TOPO_SingleWireBody), 0);
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 0), 0);      /* no BaseTopology */
    PRC_ASSERT_EQ(prc_bitwrite_uint8(ctx, w, 0), 0);    /* bounding_box_behavior */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 0), 0);      /* PtrTopology: the data is stored here */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, PRC_TYPE_TOPO_WireEdge), 0);
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 0), 0);      /* no BaseTopology */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 1), 0);      /* PtrCurve: a reference ... */
    PRC_ASSERT_EQ(prc_bitwrite_uint32(ctx, w, 1), 0);   /* ... to identifier 1 */
    PRC_ASSERT_EQ(prc_bitwrite_bit(ctx, w, 0), 0);      /* not trimmed */
}

/* Parse the buffer with the nesting count set to depth. Returns the parse's return code; checks the count after. */
static int
parse_at_depth(prc_context *ctx, const prc_bit_write_state *w, uint32_t depth)
{
    prc_bit_state r;
    prc_file_structure_exact_geometry geom;
    int code;

    prc_init_bit_state(ctx, &r, w->buf, w->byte_pos);
    memset(&geom, 0, sizeof(geom));
    ctx->internal.nano_brep_parse_depth = depth;
    code = prc_parse_exact_geometry(ctx, &r, &geom);
    PRC_ASSERT_EQ(ctx->internal.nano_brep_parse_depth, depth);
    ctx->internal.nano_brep_parse_depth = 0;
    return code;
}

int
main(void)
{
    prc_context *ctx;
    prc_bit_write_state w;
    prc_bit_state r;
    uint8_t zeros[64];
    prc_math_fct_1d f1;
    prc_math_fct_3d f3;
    int code;

    PRC_TEST_BEGIN("test_nesting_depth");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    printf("  sub-case: topology and curve pointers, below the limit\n");
    PRC_ASSERT_EQ(prc_bitwrite_init(ctx, &w, 256), 0);
    write_one_body(ctx, &w);
    PRC_ASSERT_EQ(prc_bitwrite_flush(ctx, &w), 0);
    PRC_ASSERT_EQ(parse_at_depth(ctx, &w, 0), 0);
    PRC_ASSERT_EQ(parse_at_depth(ctx, &w, LIMIT - 2), 0);

    printf("  sub-case: the curve pointer is the one that arrives at the limit\n");
    code = parse_at_depth(ctx, &w, LIMIT - 1);
    PRC_ASSERT(code < 0);

    printf("  sub-case: the topology pointer is refused at the limit\n");
    code = parse_at_depth(ctx, &w, LIMIT);
    PRC_ASSERT(code < 0);
    code = parse_at_depth(ctx, &w, LIMIT + 1000);
    PRC_ASSERT(code < 0);
    prc_bitwrite_release(ctx, &w);

    printf("  sub-case: mathematical functions refuse before reading, and below the limit read\n");
    memset(zeros, 0, sizeof(zeros));

    prc_init_bit_state(ctx, &r, zeros, sizeof(zeros));
    memset(&f1, 0, sizeof(f1));
    ctx->internal.math_fct_parse_depth = LIMIT;
    code = prc_parse_math_fct_1d(ctx, &r, &f1);
    PRC_ASSERT_EQ(code, PRC_ERROR_PARSE);
    PRC_ASSERT_EQ(r.bit_position, 0);
    PRC_ASSERT_EQ(ctx->internal.math_fct_parse_depth, LIMIT);

    prc_init_bit_state(ctx, &r, zeros, sizeof(zeros));
    memset(&f3, 0, sizeof(f3));
    code = prc_parse_math_fct_3d(ctx, &r, &f3);
    PRC_ASSERT_EQ(code, PRC_ERROR_PARSE);
    PRC_ASSERT_EQ(r.bit_position, 0);
    PRC_ASSERT_EQ(ctx->internal.math_fct_parse_depth, LIMIT);

    prc_init_bit_state(ctx, &r, zeros, sizeof(zeros));
    memset(&f1, 0, sizeof(f1));
    ctx->internal.math_fct_parse_depth = LIMIT - 1;
    (void)prc_parse_math_fct_1d(ctx, &r, &f1);
    PRC_ASSERT(r.bit_position > 0);
    PRC_ASSERT_EQ(ctx->internal.math_fct_parse_depth, LIMIT - 1);

    prc_init_bit_state(ctx, &r, zeros, sizeof(zeros));
    memset(&f3, 0, sizeof(f3));
    (void)prc_parse_math_fct_3d(ctx, &r, &f3);
    PRC_ASSERT(r.bit_position > 0);
    PRC_ASSERT_EQ(ctx->internal.math_fct_parse_depth, LIMIT - 1);
    ctx->internal.math_fct_parse_depth = 0;

    PRC_TEST_END;
}
