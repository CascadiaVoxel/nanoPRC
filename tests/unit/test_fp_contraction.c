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

/* The compressed tessellation is specified in double precision with every operation rounded, and a decision in
   it can turn on the last bit of a result. A compiler that computes a * b + c with a single rounding (a fused
   multiply-add) gives different last bits, and then a different traversal and a different mesh: with MSVC at
   /arch:AVX2 /fp:contract, 147 of the 166 files with compressed tessellations in prc-db decode differently.
   x86-64 compilers do not fuse unless told to, but ARM64 compilers do by default, so the library is built
   with the compiler's option that forbids it (CMakeLists.txt). prc_arithmetic_is_unfused is compiled into the
   library with those options, and computes a case in which the two results differ; this test asserts that this
   build gives the unfused one. It fails if the option is dropped on a platform that fuses by default. */

#include <stdint.h>
#include "prc_test.h"
#include "prc_api.h"
#include "prc_decode_compressed_tess.h"

int
main(void)
{
    PRC_TEST_BEGIN("fp_contraction");

    PRC_ASSERT(prc_arithmetic_is_unfused() == 1);

    PRC_TEST_END;
}
