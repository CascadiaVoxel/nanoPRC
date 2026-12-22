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

/* The storage order of a PRC_TYPE_MISC_GeneralTransformation. ISO 14739-1
   stores the sixteen coefficients column by column: M[0][0], M[1][0], M[2][0],
   M[3][0], M[0][1], and so on, with the translation at M[0][3], M[1][3] and
   M[2][3] (the thirteenth to fifteenth numbers), and a point is moved by
   pre-multiplying: New = matrix * Old. The API matrix is the same sixteen
   numbers in the same order, so column c, row r is matrix[4 * c + r]. Sixteen
   different numbers show that none is moved, turned or dropped, the bottom row
   included, which a placement test with a rotation and a translation does not
   show. */

#include <stdlib.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_api.h"

int main(void)
{
    prc_context *ctx;
    prc_data data;
    prc_filestructure fs;
    prc_asm_file_structure_globals globals;
    prc_ri_coordinate_system cs[1];
    prc_api_transform t;
    double p[3] = { 2.0, 3.0, 5.0 };
    int k, r, c;

    PRC_TEST_BEGIN("general transformation: storage order");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(&data, 0, sizeof(data));
    memset(&fs, 0, sizeof(fs));
    memset(&globals, 0, sizeof(globals));
    memset(cs, 0, sizeof(cs));
    cs[0].transform.transformation_type = PRC_TYPE_MISC_GeneralTransformation;
    for (k = 0; k < 16; k++)
        cs[0].transform.general_transformation.general_transform[k] = (double)(k + 1);
    globals.global_data.ref_coord_count = 1;
    globals.global_data.ref_coords = cs;
    fs.globals = &globals;
    data.file_structure_count = 1;
    data.file_struct = &fs;

    PRC_ASSERT_EQ(prc_api_get_local_coordinate_system(ctx, &data, 0, 1, &t), 0);
    PRC_ASSERT(!t.is_identity);

    /* All sixteen, in the order stored */
    for (k = 0; k < 16; k++)
        PRC_ASSERT_NEAR(t.matrix[k], (double)(k + 1), 0.0);

    /* M[row][column] is the (4 * column + row + 1)th number: the translation is the thirteenth to
       fifteenth, and the bottom row is the fourth, eighth, twelfth and sixteenth */
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            PRC_ASSERT_NEAR(t.matrix[4 * c + r], (double)(4 * c + r + 1), 0.0);
    PRC_ASSERT_NEAR(t.matrix[12], 13.0, 0.0);
    PRC_ASSERT_NEAR(t.matrix[13], 14.0, 0.0);
    PRC_ASSERT_NEAR(t.matrix[14], 15.0, 0.0);

    /* New = matrix * Old for the point (2,3,5,1): the first row is M[0][0..3] = 1, 5, 9, 13 */
    PRC_ASSERT_NEAR(t.matrix[0] * p[0] + t.matrix[4] * p[1] + t.matrix[8] * p[2] + t.matrix[12],
                    1.0 * 2.0 + 5.0 * 3.0 + 9.0 * 5.0 + 13.0, 0.0);
    PRC_ASSERT_NEAR(t.matrix[1] * p[0] + t.matrix[5] * p[1] + t.matrix[9] * p[2] + t.matrix[13],
                    2.0 * 2.0 + 6.0 * 3.0 + 10.0 * 5.0 + 14.0, 0.0);
    PRC_ASSERT_NEAR(t.matrix[2] * p[0] + t.matrix[6] * p[1] + t.matrix[10] * p[2] + t.matrix[14],
                    3.0 * 2.0 + 7.0 * 3.0 + 11.0 * 5.0 + 15.0, 0.0);

    prc_release_context(ctx);
    PRC_TEST_END;
}
