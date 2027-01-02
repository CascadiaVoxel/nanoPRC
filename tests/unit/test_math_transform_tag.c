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

/* A nonlinear 3D function is made of a left and a right half, which prc_apply_nonlinear_math_transform read as
   linear functions without looking at their tags. A half that is not linear was then read as if it were, at
   the wrong layout. It now refuses one that is not. A pair of linear halves works as before. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"
#include "prc_tessellation_exact_geom.h"

int
main(void)
{
    prc_context *ctx;
    prc_math_fct_3d_linear identity;
    prc_math_fct_3d_nonlinear nonlinear;
    prc_math_fct_3d_nonlinear other;
    prc_math_fct_3d function;
    prc_vec3 in = { 2.0, 0.0, 3.0 };
    prc_vec3 out = { 0.0, 0.0, 0.0 };
    int code;

    PRC_TEST_BEGIN("math_transform_tag");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);
    memset(&identity, 0, sizeof identity);
    memset(&nonlinear, 0, sizeof nonlinear);
    memset(&other, 0, sizeof other);
    memset(&function, 0, sizeof function);
    identity.tag = PRC_TYPE_MATH_FCT_3D_Linear;
    identity.mat[0] = identity.mat[4] = identity.mat[8] = 1.0;

    nonlinear.tag = PRC_TYPE_MATH_FCT_3D_nonLinear;
    nonlinear.d2 = 1.0;
    function.tag = PRC_TYPE_MATH_FCT_3D_nonLinear;
    function.nonlinear = &nonlinear;

    printf("  sub-case: two linear halves work\n");
    nonlinear.left_transformation.tag = PRC_TYPE_MATH_FCT_3D_Linear;
    nonlinear.left_transformation.linear = &identity;
    nonlinear.right_transformation.tag = PRC_TYPE_MATH_FCT_3D_Linear;
    nonlinear.right_transformation.linear = &identity;
    code = prc_apply_math_transform(ctx, &function, in, &out);
    PRC_ASSERT_EQ(code, 0);
    PRC_ASSERT_NEAR(out.x, 2.0 * cos(0.0), 1e-9);
    PRC_ASSERT_NEAR(out.z, 3.0, 1e-9);

    printf("  sub-case: a left half that is not linear is refused\n");
    other = nonlinear;
    nonlinear.left_transformation.tag = PRC_TYPE_MATH_FCT_3D_nonLinear;
    nonlinear.left_transformation.nonlinear = &other;
    code = prc_apply_math_transform(ctx, &function, in, &out);
    PRC_ASSERT(code != 0);

    printf("  sub-case: a right half that is not linear is refused\n");
    nonlinear.left_transformation.tag = PRC_TYPE_MATH_FCT_3D_Linear;
    nonlinear.left_transformation.linear = &identity;
    nonlinear.right_transformation.tag = PRC_TYPE_MATH_FCT_3D_nonLinear;
    nonlinear.right_transformation.nonlinear = &other;
    code = prc_apply_math_transform(ctx, &function, in, &out);
    PRC_ASSERT(code != 0);

    prc_api_release_context(ctx);

    PRC_TEST_END;
}
