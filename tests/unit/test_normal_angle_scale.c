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

/* A stored normal angle is scaled to radians by (pi/2) / (2^n - 1), the "bit_scale" of the pseudo-code of the
   compressed tessellation, and then multiplied by the stored value. Multiplying by pi/2 first and dividing after is
   equal in exact arithmetic and differs in the last bit. The decoder and the writer's simulation of it must agree to
   the last bit (the writer predicts the decoder's reversal decisions), so both take the one number from
   prc_normal_angle_scale. This test pins that number to the pseudo-code's expression, for every width the format
   allows, so a change of the order of the operations is seen. */

#include <stdint.h>
#include <math.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_parse_common.h"
#include "prc_decode_compressed_tess.h"

int
main(void)
{
    uint32_t n, a;
    uint32_t differing = 0;

    PRC_TEST_BEGIN("normal_angle_scale");

    /* The pseudo-code: bit_scale = (pi / 2) / ((2 raised to n) - 1), bit for bit, for each width */
    for (n = 1; n <= 16; n++)
    {
        double expected = (PRC_PI / 2.0) / ((double)pow(2.0, (double)n) - 1.0);

        PRC_ASSERT(prc_normal_angle_scale(n) == expected);
    }

    /* The widest angle is pi/2: the largest stored value is 2^n - 1 */
    PRC_ASSERT_NEAR(prc_normal_angle_scale(10) * 1023.0, PRC_PI / 2.0, 1e-15);
    PRC_ASSERT(prc_normal_angle_scale(10) > 0.0);

    /* The two orders do differ in the last bit for some stored values (10 bits: about a quarter of them), which is why
       the order has to be fixed: this is what the test above would not see if it were not pinned */
    for (a = 0; a < 1024; a++)
    {
        double factor_first = (double)a * prc_normal_angle_scale(10);
        double product_first = ((double)a * (PRC_PI / 2.0)) / 1023.0;

        if (factor_first != product_first)
            differing++;
    }
    PRC_ASSERT(differing > 0);

    PRC_TEST_END;
}
