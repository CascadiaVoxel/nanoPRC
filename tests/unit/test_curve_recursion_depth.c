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

/* A curve can be made of other curves: an offset or a transform has a base curve, a composite has subcurves. A
   file can make a curve its own base or part, directly or by a reference to the table of the body, and reading it
   then had no end: the guard on an offset looked at the type of the reference, which is not the type of what it
   refers to, and a composite was evaluated through its subcurves with no limit at all. Both ended with the stack
   used up. The depth is now counted and limited.

   The test builds both cycles in memory, in the form the parser would leave them. It reads them with a limit of
   64, and expects the reading to be refused (the sampling) or to stop (the evaluation) with an error given. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

int
main(void)
{
    prc_context *ctx;
    prc_crv_offset offset;
    prc_crv_composite composite;
    prc_composite_subcurve subcurve;
    prc_ptr_curve top_offset;
    prc_ptr_curve top_composite;
    prc_ptr_curve *refs[1];
    prc_nano_brep_ref_data ref_data;
    prc_curve_sampling_info info;
    prc_vec3 p;
    int code;

    PRC_TEST_BEGIN("curve_recursion_depth");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    printf("  sub-case: an offset whose base curve refers to the offset itself\n");
    memset(&offset, 0, sizeof offset);
    memset(&top_offset, 0, sizeof top_offset);
    memset(&ref_data, 0, sizeof ref_data);
    top_offset.curve_type = PRC_TYPE_CRV_Offset;
    top_offset.crv_offset = &offset;
    refs[0] = &top_offset;
    ref_data.number_of_curve_refs = 1;
    ref_data.curve_refs = refs;
    offset.base_curve.is_referenced = 1;
    offset.base_curve.curve_identifier = 1;
    ctx->internal.nano_brep_ref_current = &ref_data;
    memset(&info, 0, sizeof info);
    code = prc_get_curve_sample_info(ctx, &top_offset, &info);
    PRC_ASSERT(code < 0);
    ctx->internal.nano_brep_ref_current = NULL;
    PRC_ASSERT_EQ(ctx->internal.curve_depth, 0);

    printf("  sub-case: a composite that has itself as its one subcurve\n");
    memset(&composite, 0, sizeof composite);
    memset(&subcurve, 0, sizeof subcurve);
    memset(&top_composite, 0, sizeof top_composite);
    top_composite.curve_type = PRC_TYPE_CRV_Composite;
    top_composite.crv_composite = &composite;
    composite.parameterization.coeff_a = 1.0;
    composite.number_of_subcurves = 1;
    composite.subcurves = &subcurve;
    subcurve.ptr_curve = top_composite;
    subcurve.sense = 1;
    memset(&info, 0, sizeof info);
    code = prc_get_curve_sample_info(ctx, &top_composite, &info);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_NOT_NULL(info.curve_eval_func);
    p = info.curve_eval_func(ctx, info.curve_params, 0.5);
    (void)p;
    PRC_ASSERT_EQ(ctx->internal.curve_depth, 0);

    prc_api_release_context(ctx);

    PRC_TEST_END;
}
