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

/* prc_api_get_face_material takes the style of a face from the data behind it. An exact-geometry shell holds wires
   as well as faces, and the data behind a wire is not a face's: it has no style. The function cast it to a
   face and read the style through it, a NULL read. It now leaves the material alone for a wire. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_api.h"

int
main(void)
{
    prc_context *ctx;
    prc_api_tess tess;
    prc_api_shell shell;
    prc_api_face face;
    prc_api_material material;
    unsigned char *behind;

    PRC_TEST_BEGIN("wire_face_material");

    ctx = prc_api_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    /* A block of zeros stands in for what is behind the wire: whatever is read from it as a face has a NULL style */
    behind = (unsigned char *)calloc(1, 4096);
    PRC_ASSERT_NOT_NULL(behind);
    memset(&tess, 0, sizeof tess);
    memset(&shell, 0, sizeof shell);
    memset(&face, 0, sizeof face);
    memset(&material, 0, sizeof material);
    material.ambient_alpha = 0.25f;
    material.diffuse_alpha = 0.5f;

    face.is_exact_geom_wire = 1;
    face.reserved = behind;
    shell.num_faces = 1;
    shell.shell_faces = &face;
    tess.type = PRC_API_EXACT_GEOM;
    tess.num_shells = 1;
    tess.shells = &shell;

    prc_api_get_face_material(ctx, &tess, &material, 0);

    PRC_ASSERT_NEAR(material.ambient_alpha, 0.25, 1e-6);
    PRC_ASSERT_NEAR(material.diffuse_alpha, 0.5, 1e-6);

    free(behind);
    prc_api_release_context(ctx);

    PRC_TEST_END;
}
