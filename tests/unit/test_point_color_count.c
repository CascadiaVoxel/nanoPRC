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

/* The decoded point colour array is sized from the stored array's length, a 32-bit count from the file: four floats
   for each five bytes. The loop that fills it writes four floats for each whole five bytes, so the size must never
   be less than that. Computed in 32 bits, four times the count wraps from 0x40000000 up, the array comes out a few
   floats long, and the loop writes far past it. */

#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_parse_tess.h"

static void
check(uint32_t stored)
{
    uint64_t written = (uint64_t)(stored / 5) * 4;   /* floats the loop writes */
    uint64_t exact = (uint64_t)stored * 4 / 5;

    PRC_ASSERT((uint64_t)prc_decoded_point_color_count(stored) >= written);
    PRC_ASSERT((uint64_t)prc_decoded_point_color_count(stored) == exact);
}

int
main(void)
{
    uint32_t sizes[] = { 0, 1, 4, 5, 6, 9, 10, 15, 1000, 0x3FFFFFFFu, 0x40000000u, 0x40000004u, 0x40000005u,
        0x80000000u, 0xC0000003u, 0xFFFFFFFBu, 0xFFFFFFFFu };
    unsigned i;

    PRC_TEST_BEGIN("test_point_color_count");

    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
        check(sizes[i]);

    /* the example that wrapped to four floats */
    PRC_ASSERT(prc_decoded_point_color_count(0x40000005u) > 0x30000000u);

    PRC_TEST_END;
}
