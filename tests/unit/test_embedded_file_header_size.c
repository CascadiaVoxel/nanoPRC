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


/* prc_write_file_struct_header_size_ex gives the size of the header of a file structure with its embedded files,
   or 0 when the header could not be addressed: offsets in the file are 32 bits.

   Each file adds a 4-byte count and its bytes. The check that the total stays within 32 bits took the room that
   was left as 0xFFFFFFFF less what the file adds, and that wraps to a large number when what the file adds is
   more than 0xFFFFFFFF, so that a file of 0xFFFFFFFC bytes or more passed it. Such a file is refused now.

   The sizes are only counted, so the test gives the sizes and no bytes. The sizes that wrapped need a size_t of
   64 bits, as on 32 the sum itself wraps and was already refused. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_write_common.h"
#include "prc_write_file_structure.h"

int
main(void)
{
    prc_write_embedded_file files[2];
    static const uint8_t byte = 0;
    size_t size;

    PRC_TEST_BEGIN("test_embedded_file_header_size");

    memset(files, 0, sizeof(files));

    printf("  sub-case: a small file is counted\n");
    files[0].data = &byte;
    files[0].size = 100;
    size = prc_write_file_struct_header_size_ex(files, 1);
    PRC_ASSERT_EQ(size, prc_write_file_struct_header_size_ex(NULL, 0) + 4 + 100);

    if (sizeof(size_t) > 4)
    {
        printf("  sub-case: a file that no 32-bit offset can address is refused\n");
        files[0].size = 0xFFFFFFFCu;
        PRC_ASSERT_EQ(prc_write_file_struct_header_size_ex(files, 1), (size_t)0);
        files[0].size = 0xFFFFFFFFu;
        PRC_ASSERT_EQ(prc_write_file_struct_header_size_ex(files, 1), (size_t)0);

        printf("  sub-case: two files that together are too large are refused\n");
        files[0].size = 0x80000000u;
        files[1].data = &byte;
        files[1].size = 0x80000000u;
        PRC_ASSERT_EQ(prc_write_file_struct_header_size_ex(files, 2), (size_t)0);
    }

    PRC_TEST_END;
}
