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

/* The scale of a 3D Cartesian transformation. A non-uniform scale multiplies
   each column of the 3x3 part by its factor: x for the first column, y for the
   second, z for the third (mat(i,0) <- x * mat(i,0), and so on, for i in
   0..2). The reader once multiplied only the diagonal entries, which is the
   same for a scale alone but leaves the rest of each column unscaled when a
   rotation is present. A uniform scale multiplies the 3x3 part and not the
   bottom row, which is the homogeneous coordinate. The matrix is column-major:
   column c, row i is matrix[4 * c + i]. */

#include <stdlib.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_api.h"

static void
set_cartesian(prc_ri_coordinate_system *cs, char behavior)
{
    memset(cs, 0, sizeof(*cs));
    cs->transform.transformation_type = PRC_TYPE_MISC_CartesianTransformation;
    cs->transform.cartesian.behavior = behavior;
}

int main(void)
{
    prc_context *ctx;
    prc_data data;
    prc_filestructure fs;
    prc_asm_file_structure_globals globals;
    prc_ri_coordinate_system cs[3];
    prc_api_transform t;
    int k;

    PRC_TEST_BEGIN("cartesian transformation: scale");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(&data, 0, sizeof(data));
    memset(&fs, 0, sizeof(fs));
    memset(&globals, 0, sizeof(globals));
    globals.global_data.ref_coord_count = 3;
    globals.global_data.ref_coords = cs;
    fs.globals = &globals;
    data.file_structure_count = 1;
    data.file_struct = &fs;

    /* 1. A rotation of 90 degrees about z (x axis (0,1,0), y axis (-1,0,0), so z is (0,0,1)) and a
       non-uniform scale (2,3,4). The columns are (0,2,0), (-3,0,0) and (0,0,4). Scaling only the
       diagonal gave (0,1,0) and (-1,0,0) for the first two. */
    set_cartesian(&cs[0], PRC_TRANSFORMATION_Rotate | PRC_TRANSFORMATION_NonUniformScale);
    cs[0].transform.cartesian.rotation[0].x = 0.0;
    cs[0].transform.cartesian.rotation[0].y = 1.0;
    cs[0].transform.cartesian.rotation[0].z = 0.0;
    cs[0].transform.cartesian.rotation[1].x = -1.0;
    cs[0].transform.cartesian.rotation[1].y = 0.0;
    cs[0].transform.cartesian.rotation[1].z = 0.0;
    cs[0].transform.cartesian.non_uniform_scale.x = 2.0;
    cs[0].transform.cartesian.non_uniform_scale.y = 3.0;
    cs[0].transform.cartesian.non_uniform_scale.z = 4.0;
    PRC_ASSERT_EQ(prc_api_get_local_coordinate_system(ctx, &data, 0, 1, &t), 0);
    PRC_ASSERT_NEAR(t.matrix[0], 0.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[1], 2.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[2], 0.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[4], -3.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[5], 0.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[6], 0.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[8], 0.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[9], 0.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[10], 4.0, 1e-12);

    /* 2. A non-uniform scale alone: the diagonal (2,3,4) and nothing else */
    set_cartesian(&cs[1], PRC_TRANSFORMATION_NonUniformScale);
    cs[1].transform.cartesian.non_uniform_scale.x = 2.0;
    cs[1].transform.cartesian.non_uniform_scale.y = 3.0;
    cs[1].transform.cartesian.non_uniform_scale.z = 4.0;
    PRC_ASSERT_EQ(prc_api_get_local_coordinate_system(ctx, &data, 0, 2, &t), 0);
    for (k = 0; k < 16; k++)
    {
        double want = 0.0;
        if (k == 0) want = 2.0;
        if (k == 5) want = 3.0;
        if (k == 10) want = 4.0;
        if (k == 15) want = 1.0;
        PRC_ASSERT_NEAR(t.matrix[k], want, 1e-12);
    }

    /* 3. A uniform scale of 2 with a homogeneous coordinate (0.1, 0.2, 0.3, 1.5): the 3x3 part is
       doubled, the bottom row is the homogeneous coordinate as stored. Doubling the first eleven
       entries doubled 0.1 and 0.2 too. */
    set_cartesian(&cs[2], PRC_TRANSFORMATION_Scale | PRC_TRANSFORMATION_Homogeneous);
    cs[2].transform.cartesian.scale = 2.0;
    cs[2].transform.cartesian.homogeneous[0] = 0.1;
    cs[2].transform.cartesian.homogeneous[1] = 0.2;
    cs[2].transform.cartesian.homogeneous[2] = 0.3;
    cs[2].transform.cartesian.homogeneous[3] = 1.5;
    PRC_ASSERT_EQ(prc_api_get_local_coordinate_system(ctx, &data, 0, 3, &t), 0);
    PRC_ASSERT_NEAR(t.matrix[0], 2.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[5], 2.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[10], 2.0, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[3], 0.1, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[7], 0.2, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[11], 0.3, 1e-12);
    PRC_ASSERT_NEAR(t.matrix[15], 1.5, 1e-12);

    prc_release_context(ctx);
    PRC_TEST_END;
}
