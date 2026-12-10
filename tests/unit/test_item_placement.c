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

/* The placement of a representation item: a content entity reference that
   refers to the item may carry a local coordinate system of its own, and the
   item may carry one too. prc_api_get_item_placement takes the entity
   reference's and not the item's own: the reference's replaces it, they are
   not composed, in either order (Adobe Acrobat, on four files made for the
   purpose by Datalogics, 8 December 2026). The test uses a rotation of 90
   degrees about z and a translation, which do not commute, so a composition
   in either order is seen. */

#include <stdlib.h>
#include <string.h>
#include "prc_test.h"
#include "prc_context.h"
#include "prc_data.h"
#include "prc_api.h"

static void
set_general(prc_ri_coordinate_system *cs, const double *m)
{
    memset(cs, 0, sizeof(*cs));
    cs->transform.transformation_type = PRC_TYPE_MISC_GeneralTransformation;
    memcpy(&cs->transform.general_transformation.general_transform, m, sizeof(double) * 16);
}

int main(void)
{
    /* Column-major. Coordinate system 1: rotate 90 degrees about z. 2: translate by (10, 0, 0). */
    const double rot[16] = { 0, 1, 0, 0,  -1, 0, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };
    const double trn[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  10, 0, 0, 1 };
    prc_context *ctx;
    prc_data data;
    prc_filestructure fs;
    prc_asm_file_structure_globals globals;
    prc_ri_coordinate_system cs[2];
    prc_api_part item;
    prc_api_transform t;
    double p[3] = { 1.0, 0.0, 0.0 };
    double x, y;

    PRC_TEST_BEGIN("item placement: entity reference replaces item");

    ctx = prc_new_context(NULL);
    PRC_ASSERT_NOT_NULL(ctx);

    memset(&data, 0, sizeof(data));
    memset(&fs, 0, sizeof(fs));
    memset(&globals, 0, sizeof(globals));
    set_general(&cs[0], rot);
    set_general(&cs[1], trn);
    globals.global_data.ref_coord_count = 2;
    globals.global_data.ref_coords = cs;
    fs.globals = &globals;
    data.file_structure_count = 1;
    data.file_struct = &fs;

    /* Neither: the identity */
    memset(&item, 0, sizeof(item));
    PRC_ASSERT_EQ(prc_api_get_item_placement(ctx, &data, &item, &t), 0);
    PRC_ASSERT(t.is_identity);

    /* The item's own only (system 1, the rotation): (1,0,0) -> (0,1,0) */
    item.biased_local_coordinate_index = 1;
    PRC_ASSERT_EQ(prc_api_get_item_placement(ctx, &data, &item, &t), 0);
    x = t.matrix[0] * p[0] + t.matrix[4] * p[1] + t.matrix[12];
    y = t.matrix[1] * p[0] + t.matrix[5] * p[1] + t.matrix[13];
    PRC_ASSERT_NEAR(x, 0.0, 1e-12);
    PRC_ASSERT_NEAR(y, 1.0, 1e-12);

    /* The entity reference's only (system 2, the translation): (1,0,0) -> (11,0,0) */
    item.biased_local_coordinate_index = 0;
    item.has_entity_ref = 1;
    item.entity_ref.file_index = 0;
    item.entity_ref.biased_local_coordinate_index = 2;
    PRC_ASSERT_EQ(prc_api_get_item_placement(ctx, &data, &item, &t), 0);
    x = t.matrix[0] * p[0] + t.matrix[4] * p[1] + t.matrix[12];
    PRC_ASSERT_NEAR(x, 11.0, 1e-12);

    /* Both: the reference's translation alone, the item's rotation is lost:
       (1,0,0) -> (11,0,0). The item's rotation first then the translation would
       give (10,1,0), the other order (0,11,0). */
    item.biased_local_coordinate_index = 1;
    PRC_ASSERT_EQ(prc_api_get_item_placement(ctx, &data, &item, &t), 0);
    x = t.matrix[0] * p[0] + t.matrix[4] * p[1] + t.matrix[12];
    y = t.matrix[1] * p[0] + t.matrix[5] * p[1] + t.matrix[13];
    PRC_ASSERT_NEAR(x, 11.0, 1e-12);
    PRC_ASSERT_NEAR(y, 0.0, 1e-12);

    /* A reference that names no such system is an error, and nothing is applied */
    item.entity_ref.biased_local_coordinate_index = 7;
    item.biased_local_coordinate_index = 0;
    PRC_ASSERT(prc_api_get_item_placement(ctx, &data, &item, &t) != 0);
    PRC_ASSERT(t.is_identity);

    /* An entity reference's index is ignored when the item has no reference */
    item.has_entity_ref = 0;
    item.entity_ref.biased_local_coordinate_index = 2;
    PRC_ASSERT_EQ(prc_api_get_item_placement(ctx, &data, &item, &t), 0);
    PRC_ASSERT(t.is_identity);

    prc_release_context(ctx);
    PRC_TEST_END;
}
