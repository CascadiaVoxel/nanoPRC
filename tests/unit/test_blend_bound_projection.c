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


/* The closest point of a blend's bound surface to a point, in closed form
   (prc_project_onto_blend_bound_analytic), for the four surfaces a blend runs
   between in practice: a plane, a cylinder, a sphere and a torus, each with and
   without a placement. A point on a cylinder's axis or at a sphere's centre has
   no unique closest point and is left to the numeric projection (0 returned),
   as is any other type of surface. */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "prc_test.h"
#include "prc_tessellation_exact_geom.h"

#define EPS 1e-9

static void
place(prc_trans_3d *t, prc_exact_geom_transform *x, double tx, double ty, double tz)
{
    memset(t, 0, sizeof(*t));
    t->behavior = PRC_TRANSFORMATION_Translate;
    t->translation.x = tx;
    t->translation.y = ty;
    t->translation.z = tz;
    PRC_ASSERT_EQ(prc_exact_geom_set_transform(NULL, x, t), 0);
}

static double
dist(prc_vec3 a, prc_vec3 b)
{
    return sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}

static void
test_plane(void)
{
    prc_surf_plane plane;
    prc_type_surf surf;
    prc_vec3 p = { 1.0, 2.0, 3.0 }, out = { 0, 0, 0 };

    memset(&plane, 0, sizeof(plane));
    memset(&surf, 0, sizeof(surf));
    surf.surface_type = PRC_TYPE_SURF_Plane;
    surf.surf_plane = &plane;

    /* The plane z = 0 */
    plane.exact_geom_transform.is_identity = 1;
    PRC_ASSERT_EQ(prc_project_onto_blend_bound_analytic(NULL, &surf, p, &out), 1);
    PRC_ASSERT_NEAR(out.x, 1.0, EPS);
    PRC_ASSERT_NEAR(out.y, 2.0, EPS);
    PRC_ASSERT_NEAR(out.z, 0.0, EPS);

    /* The plane z = 5 */
    place(&plane.transform, &plane.exact_geom_transform, 0.0, 0.0, 5.0);
    PRC_ASSERT_EQ(prc_project_onto_blend_bound_analytic(NULL, &surf, p, &out), 1);
    PRC_ASSERT_NEAR(out.x, 1.0, EPS);
    PRC_ASSERT_NEAR(out.y, 2.0, EPS);
    PRC_ASSERT_NEAR(out.z, 5.0, EPS);
}

static void
test_cylinder(void)
{
    prc_surf_cylinder cyl;
    prc_type_surf surf;
    prc_vec3 p = { 14.0, 0.0, 7.0 }, axis_point = { 10.0, 0.0, 7.0 }, out = { 0, 0, 0 };

    memset(&cyl, 0, sizeof(cyl));
    memset(&surf, 0, sizeof(surf));
    surf.surface_type = PRC_TYPE_SURF_Cylinder;
    surf.surf_cylinder = &cyl;
    cyl.radius = 2.0;
    cyl.has_transform = 1;
    place(&cyl.transform, &cyl.exact_geom_transform, 10.0, 0.0, 0.0);

    /* Axis along z through (10, 0): the point is 4 from it, so the closest is 2 from it, on the same side */
    PRC_ASSERT_EQ(prc_project_onto_blend_bound_analytic(NULL, &surf, p, &out), 1);
    PRC_ASSERT_NEAR(out.x, 12.0, EPS);
    PRC_ASSERT_NEAR(out.y, 0.0, EPS);
    PRC_ASSERT_NEAR(out.z, 7.0, EPS);

    /* On the axis: no unique closest point */
    PRC_ASSERT_EQ(prc_project_onto_blend_bound_analytic(NULL, &surf, axis_point, &out), 0);
}

static void
test_sphere(void)
{
    prc_surf_sphere sphere;
    prc_type_surf surf;
    prc_vec3 p = { 0.0, 0.0, 6.0 }, centre = { 0.0, 0.0, 0.0 }, out = { 0, 0, 0 };

    memset(&sphere, 0, sizeof(sphere));
    memset(&surf, 0, sizeof(surf));
    surf.surface_type = PRC_TYPE_SURF_Sphere;
    surf.surf_sphere = &sphere;
    sphere.radius = 3.0;

    PRC_ASSERT_EQ(prc_project_onto_blend_bound_analytic(NULL, &surf, p, &out), 1);
    PRC_ASSERT_NEAR(out.x, 0.0, EPS);
    PRC_ASSERT_NEAR(out.y, 0.0, EPS);
    PRC_ASSERT_NEAR(out.z, 3.0, EPS);
    PRC_ASSERT_EQ(prc_project_onto_blend_bound_analytic(NULL, &surf, centre, &out), 0);
}

static void
test_torus(void)
{
    prc_surf_torus torus;
    prc_type_surf surf;
    prc_vec3 p = { 8.0, 0.0, 0.5 }, ring = { 5.0, 0.0, 0.0 }, out = { 0, 0, 0 };
    double len;

    memset(&torus, 0, sizeof(torus));
    memset(&surf, 0, sizeof(surf));
    surf.surface_type = PRC_TYPE_SURF_Torus;
    surf.surf_torus = &torus;
    torus.major_radius = 5.0;
    torus.minor_radius = 1.0;

    /* On the tube 1 from the ring circle, in the direction of the point from it */
    PRC_ASSERT_EQ(prc_project_onto_blend_bound_analytic(NULL, &surf, p, &out), 1);
    PRC_ASSERT_NEAR(dist(out, ring), 1.0, EPS);
    len = dist(p, ring);
    PRC_ASSERT_NEAR(out.x, 5.0 + 3.0 / len, EPS);
    PRC_ASSERT_NEAR(out.y, 0.0, EPS);
    PRC_ASSERT_NEAR(out.z, 0.5 / len, EPS);
}

static void
test_other_type(void)
{
    prc_surf_cone cone;
    prc_type_surf surf;
    prc_vec3 p = { 1.0, 1.0, 1.0 }, out = { 0, 0, 0 };

    memset(&cone, 0, sizeof(cone));
    memset(&surf, 0, sizeof(surf));
    surf.surface_type = PRC_TYPE_SURF_Cone;
    surf.surf_cone = &cone;
    PRC_ASSERT_EQ(prc_project_onto_blend_bound_analytic(NULL, &surf, p, &out), 0);
}

int
main(void)
{
    test_plane();
    test_cylinder();
    test_sphere();
    test_torus();
    test_other_type();
    return 0;
}
