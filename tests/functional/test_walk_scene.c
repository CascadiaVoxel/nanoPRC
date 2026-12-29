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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "prc_api.h"

#ifndef EXAMPLE_CUBE_PDF
#define EXAMPLE_CUBE_PDF "examples/cube.pdf"
#endif

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL (%s:%d): %s\n", __FILE__, __LINE__, (msg)); \
            return 1;                                                         \
        }                                                                     \
    } while (0)

typedef struct
{
    uint32_t part_count;
    uint32_t extra_wire_count;
    uint32_t markup_count;
    uint32_t total_vertices;
    int      stop_after;
} walk_counter;

static int
count_visitor(prc_context *ctx, prc_api_data data,
    const prc_api_scene_instance *inst, void *user_data)
{
    walk_counter *wc = (walk_counter *)user_data;
    (void)ctx;
    (void)data;

    if (inst->kind == PRC_API_SCENE_ITEM_PART)
        wc->part_count++;
    else if (inst->kind == PRC_API_SCENE_ITEM_EXTRA_WIRE)
        wc->extra_wire_count++;
    else if (inst->kind == PRC_API_SCENE_ITEM_MARKUP)
        wc->markup_count++;

    if (inst->tess != NULL)
        wc->total_vertices += (uint32_t)inst->tess->tess_vertices.num_vertices;

    if (wc->stop_after > 0 &&
        (int)(wc->part_count + wc->extra_wire_count + wc->markup_count) >= wc->stop_after)
    {
        return 42;
    }

    return 0;
}

static int
test_invalid_params(void)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_api_data data = NULL;
    walk_counter wc;

    memset(&wc, 0, sizeof(wc));
    CHECK(ctx != NULL, "prc_api_new_context failed");

    CHECK(prc_api_walk_scene(NULL, NULL, NULL, count_visitor, &wc, NULL, NULL, NULL)
        == PRC_API_ERROR_PARAMETER, "expected PRC_API_ERROR_PARAMETER for NULL ctx");

    data = prc_api_open_contents(ctx, EXAMPLE_CUBE_PDF);
    CHECK(data != NULL, "prc_api_open_contents(cube.pdf) failed");

    CHECK(prc_api_walk_scene(ctx, data, NULL, NULL, &wc, NULL, NULL, NULL)
        == PRC_API_ERROR_PARAMETER, "expected PRC_API_ERROR_PARAMETER for NULL callback");

    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);
    prc_api_print_error_stack(ctx);
    CHECK(prc_api_release_context(ctx) == 0, "memory leak detected on invalid param test");
    return 0;
}

static int
test_walk_cube_pdf(void)
{
    prc_context *ctx = prc_api_new_context(NULL);
    prc_api_data data = NULL;
    prc_api_walk_options opts;
    walk_counter wc;
    double bmin[3] = { 0.0, 0.0, 0.0 };
    double bmax[3] = { 0.0, 0.0, 0.0 };
    uint8_t has_bounds = 0;

    CHECK(ctx != NULL, "prc_api_new_context failed");
    data = prc_api_open_contents(ctx, EXAMPLE_CUBE_PDF);
    CHECK(data != NULL, "prc_api_open_contents(cube.pdf) failed");

    /* 1. Default walk (visible parts only) */
    memset(&wc, 0, sizeof(wc));
    CHECK(prc_api_walk_scene(ctx, data, NULL, count_visitor, &wc, bmin, bmax, &has_bounds) == 0,
        "prc_api_walk_scene(cube.pdf) failed");
    CHECK(wc.part_count == 1, "expected 1 visible part in cube.pdf");
    CHECK(wc.extra_wire_count == 0, "expected 0 extra wires with default options");
    CHECK(wc.markup_count == 0, "expected 0 markups with default options");
    CHECK(wc.total_vertices > 0, "expected non-zero vertices in cube.pdf");
    CHECK(has_bounds == 1, "expected valid scene bounds for cube.pdf");
    CHECK(bmax[0] > bmin[0] && bmax[1] > bmin[1] && bmax[2] > bmin[2],
        "expected non-degenerate bounding box for cube.pdf");

    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);

    /* 2. Early-exit propagation (on a fresh open handle) */
    data = prc_api_open_contents(ctx, EXAMPLE_CUBE_PDF);
    CHECK(data != NULL, "prc_api_open_contents(cube.pdf) failed on pass 2");
    memset(&wc, 0, sizeof(wc));
    wc.stop_after = 1;
    memset(&opts, 0, sizeof(opts));
    opts.include_hidden = 1;
    opts.include_extra_wires = 1;
    opts.include_markups = 1;
    CHECK(prc_api_walk_scene(ctx, data, &opts, count_visitor, &wc, NULL, NULL, NULL) == 42,
        "expected callback early-stop return value 42");

    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);
    CHECK(prc_api_release_context(ctx) == 0, "memory leak detected in test_walk_cube_pdf");
    return 0;
}

typedef struct
{
    uint32_t count;
    double   world_pos[3];
    double   bbox_min[3];
    double   bbox_max[3];
    uint8_t  visible;
    uint8_t  is_removed;
} hierarchy_record;

typedef struct
{
    hierarchy_record items[8];
    uint32_t         num_items;
} hierarchy_capture;

static int
capture_hierarchy_visitor(prc_context *ctx, prc_api_data data,
    const prc_api_scene_instance *inst, void *user_data)
{
    hierarchy_capture *cap = (hierarchy_capture *)user_data;
    (void)ctx;
    (void)data;

    if (inst->kind != PRC_API_SCENE_ITEM_PART)
        return 0;

    if (cap->num_items < 8)
    {
        hierarchy_record *rec = &cap->items[cap->num_items++];
        double origin[3] = { 0.0, 0.0, 0.0 };
        prc_api_transform_point(&inst->world_transform, origin, rec->world_pos);
        memcpy(rec->bbox_min, inst->world_bbox_min, sizeof(double) * 3);
        memcpy(rec->bbox_max, inst->world_bbox_max, sizeof(double) * 3);
        rec->visible = inst->visible;
        rec->is_removed = inst->is_removed;
    }
    return 0;
}

static int
test_two_level_transform_and_visibility(void)
{
    static const double positions[9] = {
        0.0, 0.0, 0.0,
        1.0, 0.0, 0.0,
        0.0, 1.0, 0.0
    };
    static const uint32_t indices[3] = { 0, 1, 2 };
    static const uint32_t face_counts[1] = { 1 };

    prc_context *ctx;
    prc_api_write_tessellation wtess;
    prc_api_write_rep_item wri;
    prc_api_write_node leaf;
    prc_api_write_node parent;
    prc_api_write_node *children[1];
    uint8_t *prc_buf = NULL;
    size_t prc_size = 0;
    prc_api_data data = NULL;
    hierarchy_capture cap;
    double scene_min[3] = { 0.0, 0.0, 0.0 };
    double scene_max[3] = { 0.0, 0.0, 0.0 };
    uint8_t has_scene_bounds = 0;

    memset(&wtess, 0, sizeof(wtess));
    wtess.kind = PRC_API_WRITE_TESS_KIND_TRIANGLES;
    wtess.positions = positions;
    wtess.num_positions = 3;
    wtess.tri_indices = indices;
    wtess.num_triangles = 1;
    wtess.face_tri_counts = face_counts;
    wtess.num_faces = 1;

    memset(&wri, 0, sizeof(wri));
    wri.kind = PRC_API_WRITE_RI_SURFACE;
    wri.biased_tessellation_index = 1;

    /* Leaf translated by (+5, 0, 0) */
    memset(&leaf, 0, sizeof(leaf));
    leaf.name = "TranslatedLeaf";
    leaf.rep_items = &wri;
    leaf.num_rep_items = 1;
    leaf.bbox_max[0] = 1.0;
    leaf.bbox_max[1] = 1.0;
    leaf.has_transform = 1;
    leaf.is_identity = 0;
    leaf.transform[0] = 1.0;
    leaf.transform[5] = 1.0;
    leaf.transform[10] = 1.0;
    leaf.transform[12] = 5.0;
    leaf.transform[15] = 1.0;

    /* Parent translated by (+10, +20, +30) -> accumulated world origin = (15, 20, 30) */
    children[0] = &leaf;
    memset(&parent, 0, sizeof(parent));
    parent.name = "ParentAssembly";
    parent.has_transform = 1;
    parent.is_identity = 0;
    parent.transform[0] = 1.0;
    parent.transform[5] = 1.0;
    parent.transform[10] = 1.0;
    parent.transform[12] = 10.0;
    parent.transform[13] = 20.0;
    parent.transform[14] = 30.0;
    parent.transform[15] = 1.0;
    parent.children = children;
    parent.num_children = 1;

    ctx = prc_api_new_context(NULL);
    CHECK(ctx != NULL, "prc_api_new_context failed");

    CHECK(prc_api_write_prc_buffer(ctx, "TransformHierarchyTest", &parent,
        &wtess, 1, &prc_buf, &prc_size) == 0,
        "prc_api_write_prc_buffer failed");

    data = prc_api_open_buffer(ctx, prc_buf, prc_size);
    prc_api_write_prc_buffer_free(ctx, prc_buf);
    CHECK(data != NULL, "prc_api_open_buffer failed");

    memset(&cap, 0, sizeof(cap));
    CHECK(prc_api_walk_scene(ctx, data, NULL, capture_hierarchy_visitor, &cap,
        scene_min, scene_max, &has_scene_bounds) == 0,
        "prc_api_walk_scene failed on two-level assembly");

    CHECK(cap.num_items == 1, "expected 1 flattened instance");
    CHECK(cap.items[0].visible == 1 && cap.items[0].is_removed == 0,
        "expected visible == 1 and is_removed == 0");
    CHECK(fabs(cap.items[0].world_pos[0] - 15.0) < 1e-6 &&
          fabs(cap.items[0].world_pos[1] - 20.0) < 1e-6 &&
          fabs(cap.items[0].world_pos[2] - 30.0) < 1e-6,
        "accumulated two-level world transform mismatch (expected 15, 20, 30)");
    CHECK(has_scene_bounds == 1 &&
          fabs(scene_min[0] - 15.0) < 1e-6 &&
          fabs(scene_max[0] - 16.0) < 1e-6 &&
          fabs(scene_min[1] - 20.0) < 1e-6 &&
          fabs(scene_max[1] - 21.0) < 1e-6,
        "scene world bounding box mismatch");

    prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL);
    CHECK(prc_api_release_context(ctx) == 0,
        "memory leak detected in test_two_level_transform_and_visibility");
    return 0;
}

int
main(void)
{
    if (test_invalid_params() != 0)
        return 1;
    if (test_walk_cube_pdf() != 0)
        return 1;
    if (test_two_level_transform_and_visibility() != 0)
        return 1;
    printf("test_walk_scene: all checks passed\n");
    return 0;
}
