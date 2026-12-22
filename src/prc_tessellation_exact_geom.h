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

#ifndef PRC_TESSELLATION_EXACT_GEOMETRY_H
#define PRC_TESSELLATION_EXACT_GEOMETRY_H

#include "prc_data.h"
#include "prc_parse_common.h"
#include "prc_diag_env.h"

typedef enum
{
    PRC_NOT_ISO_TORUS_CIRCLE,
    PRC_MINOR_ISO_TORUS_CIRCLE,
    PRC_MAJOR_ISO_TORUS_CIRCLE
} prc_iso_torus_circle_t;

typedef struct prc_iso_torus_circle_data_s
{
    prc_iso_torus_circle_t type;
    prc_vec3 center;
    prc_vec3 normal;
} prc_iso_torus_circle;


/* One tessellation of a surface's full natural uv domain on a regular,
   curvature-adaptive grid (same refinement prc_tessellate_surface's
   untrimmed path already used) -- shared by the untrimmed path and by
   prc_tessellate_trimmed_face, which keeps whichever cells fall inside a
   face's trim loop(s) and only needs to ear-clip-fill the thin leftover
   fringe. Caller owns and must free grid->uv and grid->verts */
typedef struct prc_regular_grid_s
{
    prc_vec2 *uv;
    prc_exact_geom_vertex *verts;
    uint32_t vertex_samples_u;
    uint32_t vertex_samples_v;
    uint8_t wrap_u;
    uint8_t wrap_v;
} prc_regular_grid;

/* An undirected pair of grid vertex indices, used to represent one boundary
   edge while tracing the outline of a classified grid's kept cells */
typedef struct prc_uint32_pair_s
{
    uint32_t a;
    uint32_t b;
} prc_uint32_pair;

/* Diagnostic output of the exact geometry tessellation. All of it is off; set one to 1 to get it.
   PRC_DEBUG_EARCLIP: the ring state when ear clipping is stuck, and the loops sampled.
   CHECK_SURFACE_PROJECTION: after each loop is projected onto its surface, evaluates it back and
   prints every sample (about 100,000 lines for a model with 200 NURBS faces).
   PRC_DEBUG_TORUS_TRIM: the trimmed grid and the torus loop mapping.
   PRC_DEBUG_TESSELLATION_TRACE: the remaining prints, to stdout and stderr. */
#define PRC_DEBUG_EARCLIP 0
#define CHECK_SURFACE_PROJECTION 0
#define PRC_DEBUG_TORUS_TRIM 0
#define PRC_DEBUG_TESSELLATION_TRACE 0

#define ANA_CURVE_SAMPLE 4

/* How far apart the end of one coedge and the start of the next may be before the loop is taken to
   be broken. At 1e-6 the loops of some real files were all taken as broken, and a face with no
   unbroken loop is drawn as its whole surface */
#define LOOP_DEGENERACY_TEST 1e-3

/* Numbers that look like precisions but are not part of how finely a surface or a curve is drawn: they
   decide a fact about the geometry, or step a numerical derivative, so they are the same at every
   quality level and are not in prc_exact_geom_params. */
/* How close a face's span in one parameter must be to the surface's period for the face to be taken
   as going all the way round */
#define PRC_PERIOD_WRAP_TOLERANCE 1e-4
/* The step of the numerical derivative that gives the normal of a flat face */
#define PRC_PLANE_NORMAL_STEP 1e-2
/* A curve segment or a tangent shorter than this is taken as having no length (it is not divided by) */
#define PRC_CURVE_NO_LENGTH 1e-1
   /* Largest B-spline degree the fixed-size basis function buffers below can hold */
#define PRC_BSPLINE_MAX_DEGREE 15
/* Caps on the passes of the two fringe diagonal swaps (each pass swaps a triangle at most once) */
#define PRC_FRINGE_DELAUNAY_MAX_PASSES 256
#define PRC_FRINGE_SWAP_MAX_PASSES 8
#define VERTEX_COINCIDENCE_TOLERANCE 1e-7

/* How finely exact geometry is drawn: every number that sets the fineness of a curve or a surface
   sample, or the depth of a subdivision, and nothing else. There is one of these for each quality level
   (prc_api_quality), and the tessellation code reads it through prc_exact_geom_params(ctx); it never
   tests the level itself. PRC_API_QUALITY_EXACT holds the values that were fixed numbers before the
   quality setting existed, so its output is the output of that time. */
typedef struct prc_exact_geom_params_s
{
    /* Curves */
    uint32_t curve_samples;
    double curve_precision;
    /* If not 0, the curve precision is this fraction of the diagonal of the body being tessellated (see
       prc_exact_geom_curve_precision), and curve_precision is what it falls back to for a body whose size is
       not known. 0: curve_precision as it stands */
    double curve_precision_rel;
    /* A surface of no particular type, and one of each type */
    uint32_t surface_samples;
    double surface_precision;
    uint32_t surface_max_samples;
    /* If not 0, a surface starts its refinement from at most this many samples along an axis that is not a
       straight line, whatever its type (a type's own number is higher for the analytic ones). 0: the type's
       own number */
    uint32_t initial_samples_cap;
    /* If surface_tolerance_rel is not 0, the sag tolerance of a face's grid is this fraction of the diagonal
       of the face (found from its grid vertices), but not below surface_tolerance_floor_rel times the diagonal
       of the body, instead of the precision of the surface's type. 0: the type's precision */
    double surface_tolerance_rel;
    double surface_tolerance_floor_rel;
    /* If not 0, a trimmed NURBS face's grid is given at least this many cells across the mean width of its
       region (the area of its loops over half their length), up to the type's maximum, so that a thin
       region is not drawn with a single row of cells. 0: not done */
    double grid_width_cells;
    /* 1: a trimmed face whose loops do not go round the surface has its grid made over the box of its loops
       (with a margin of 5%), when that box is under half of the domain in an axis, instead of over the whole
       domain. 0: the whole domain */
    uint32_t grid_narrow_to_loops;
    double cylinder_precision;
    uint32_t cylinder_max_samples;
    double cone_precision;
    uint32_t cone_max_samples;
    double sphere_precision;
    uint32_t sphere_max_samples;
    double torus_precision;
    uint32_t torus_max_samples;
    double cylindrical_precision;
    uint32_t cylindrical_max_samples;
    double extrusion_precision;
    uint32_t extrusion_max_samples;
    double ruled_precision;
    uint32_t ruled_max_samples;
    double revolution_precision;
    uint32_t revolution_max_samples;
    double plane_precision;
    uint32_t plane_max_samples;
    double nurbs_precision;
    uint32_t nurbs_max_samples;
    /* Depth of prc_subdivide_trim_boundary_triangle's midpoint splits: a piece at this depth has edges
       2^-depth of the grid cell's. Only the pieces the trim curve crosses are split again, so the count
       grows about 2x per level along the curve, not 4x */
    uint32_t trim_boundary_max_depth;
    /* 1: where one chain of consecutive loop segments crosses a piece of prc_subdivide_trim_boundary_triangle
       (a loop corner may lie inside it), the part inside the region is cut out exactly (the chain and the
       piece's own edges make the polygon), instead of splitting the piece down to trim_boundary_max_depth and
       keeping or dropping what is left whole. With 0 a coarse depth leaves a hole where such a piece is dropped
       and a fold where its corners are moved onto the loops. */
    uint32_t trim_boundary_exact_clip;
    /* 1: the fringe of a trimmed NURBS face is joined to its loops: a fringe vertex on a loop segment is
       moved onto the loop's 3D polyline, and every loop point becomes a vertex of the mesh (by splitting the
       triangle that owns the boundary edge it lies on), so that two faces that share an edge share its line.
       A move or a split that would turn a triangle round, or tilt it, is not made. 0: not done */
    uint32_t trim_boundary_stitch;
    /* Safety cap on prc_subdivide_curved_triangle's recursion (3^depth leaf triangles worst case per
       boundary ear-clip triangle). Kept low for now while debugging -- raise once the trim shape itself
       is confirmed correct */
    uint32_t curved_loop_max_depth;
    /* Cap on prc_split_curved_triangle_edges's recursion, each level halving at least one edge in uv */
    uint32_t curved_edge_split_max_depth;
} prc_exact_geom_params;

/* The numbers for the quality level of this context. Never NULL. */
const prc_exact_geom_params *prc_exact_geom_params_for(const prc_context *ctx);
/* The curve precision of this context for the body being tessellated: curve_precision_rel times its diagonal
   if the level has one and the diagonal is known, else curve_precision */
double prc_exact_geom_curve_precision(const prc_context *ctx);
/* The most samples a curve is refined to before it is taken as sampled finely enough: 256 for a level whose
   curve precision is relative to the body, and 0 (no cap) for the others */
uint32_t prc_exact_geom_curve_max_samples(const prc_context *ctx);
/* The diagonal of a body's box (0 if it is not known): see prc_approximate_objects_exact_geom */
double prc_exact_geom_body_diagonal(const prc_topo *topo);
/* The numbers of one level, for a test that compares the levels; a value outside the three gives FAST's */
const prc_exact_geom_params *prc_exact_geom_params_of_level(int quality_level);

/* A standard type for curve sampling */
typedef prc_vec3(*curve_func)(prc_context *ctx, void *params, double input);

/* And for surfaces */
typedef prc_vec3(*surface_func)(prc_context *ctx, void *params, double u, double v);

/* Something to hold loop samples that should be sufficiently fine to use
   in the tessellation of a surface. These will be boundary points that should
   be included in the tessellation of the surface */
typedef struct prc_loop_samples_s
{
    uint32_t num_samples;
    prc_vec3 *samples;
    prc_vec2 *uv_samples;
    uint8_t is_outer_loop;
    /* Full 2*pi turns this loop winds around each periodic uv axis before
       closing back up (0 if it is a genuine simple polygon within one tile).
       Set by prc_map_loops_to_surface, consulted by prc_tessellate_surface
       to pick between the closed-loop and seam-cut periodic tessellation
       paths */
    int32_t wind_u;
    int32_t wind_v;
    /* Set by prc_sample_loop when every sample coincides (e.g. a loop
       trimmed down to a cone's apex): such a loop bounds zero area and must
       not be fed to the hole/ear-clip machinery or an angular (atan2-based)
       uv mapping, both of which are numerically unstable or meaningless for
       a degenerate single point */
    uint8_t is_point_loop;
    /* Set for the two loops of a band of a torus that wind in v. A loop travelling in the increasing
       direction of u has the material on its left at larger v, but one travelling in the increasing
       direction of v has it at smaller u, so for these loops the side that a positive winding bounds
       is the reverse of the one a loop that winds in u bounds. A single loop that winds is not marked */
    uint8_t side_by_axis;
} prc_loop_samples;

/* Marks the outer loop of a planar face from how its loops nest in uv; with allow_regions
   set, loops that no other loop contains are all marked outer (separate regions of one face)
   instead of failing. prc_triangulate_planar_regions triangulates the result: each outer
   loop with the loops inside it as its holes. The caller frees *verts_out and *triangles_out */
int prc_assign_outer_loop_by_nesting(prc_context *ctx, uint32_t num_loops, prc_loop_samples *loop_samples,
    int allow_regions);
/* On a surface that closes on itself a loop that does not wind round the axis can be mapped a whole
   period away from the loop that contains it: shifts each loop whose first sample is outside the largest
   loop by a whole period of u or v (0 = that axis does not close) when that puts it inside */
void prc_shift_loops_into_largest(uint32_t num_loops, prc_loop_samples *loop_samples, double period_u,
    double period_v);
/* Carries the displacement of boundary vertices that were moved onto a loop that lies off the surface over
   the vertices within one grid step of them (grid vertices, then fringe vertices, in verts; surface_pos is
   the surface position of each fringe vertex; moved marks the boundary vertices). Does nothing unless some
   boundary vertex moved by more than near_distance */
void prc_warp_trim_boundary(prc_context *ctx, const prc_vec2 *grid_uv, uint32_t grid_n, const prc_vec2 *fringe_uv,
    uint32_t fringe_n, prc_exact_geom_vertex *verts, const float *surface_pos, const uint8_t *moved,
    double near_distance, double step_u, double step_v);
/* Removes the triangles of a face's mesh that have no area (two corners on one vertex, or all three on a line),
   removing them and not collapsing them, for the reasons given where it is defined; returns how many */
uint32_t prc_drop_degenerate_triangles(prc_exact_geom_tess_data *tess_data);
void prc_mark_loops_by_nesting_depth(uint32_t num_loops, prc_loop_samples *loop_samples);
int prc_triangulate_planar_regions(prc_context *ctx, uint32_t num_loops, prc_loop_samples *loop_samples,
    prc_vec2 **verts_out, uint32_t *num_verts_out,
    uint32_t **triangles_out, uint32_t *num_triangles_out);

/* Whether the loops of a planar face, in uv, cross themselves or each other (a segment crossing another
   inside both; touching and shared ends do not count). A face with such an outline cannot be triangulated as
   given. Gives 0 without testing when the loops hold more than 20000 samples in all */
int prc_planar_loops_cross(uint32_t num_loops, const prc_loop_samples *loop_samples);

typedef struct prc_coedge_samples_s
{
    uint32_t num_samples;
    prc_vec3 *samples;
} prc_coedge_samples;

typedef struct prc_surface_sampling_info_s
{
    uint8_t u_periodic;
    uint8_t v_periodic;
    uint8_t u_linear;
    uint8_t v_linear;
    double u_period;
    double v_period;

    double start_u;
    double end_u;
    double start_v;
    double end_v;
    uint32_t max_samples_u;
    uint32_t max_samples_v;

    double precision_u;
    double precision_v;

    uint32_t num_samples_u;
    uint32_t num_samples_v;
} prc_surface_sampling_info;

typedef struct prc_curve_sampling_info_s
{
    double start;
    double end;
    uint32_t num_samples;
    void *curve_params;
    curve_func curve_eval_func;
} prc_curve_sampling_info;

typedef struct prc_surface_params_s
{
    void *surface_params;
    uint32_t num_loops;
    prc_loop_samples *loop_samples;
    /* A NURBS surface closed along an axis, sampled for a face whose outline crosses the seam: the period of
       that axis and the start of its domain (period 0: the evaluation does not wrap). A parameter outside the
       domain is taken back into it by whole periods, so the face can be sampled past the end of the domain
       instead of the evaluation holding the edge. */
    double wrap_period_u, wrap_period_v;
    double wrap_start_u, wrap_start_v;
} prc_surface_params;

/* Base prototypes */
int prc_get_surface_data(prc_context *ctx, prc_type_surf *surface, prc_surface_sampling_info *sampling_info);

/* Core prototypes */
/* Whether the coedges of a loop meet end to start within tol (see its definition) */
int prc_loop_coedges_chain(const prc_coedge_samples *coedge_samples, uint32_t num_coedges, double tol);
/* Builds the regular uv grid of a surface, refined by doubling the sample count along an axis until the
   surface's midpoint is within the axis's precision of the midpoint of each straight cell edge there (or the
   axis's maximum sample count is reached). On a periodic axis the cells run round to the start again, and the
   last cell ends at the end of the domain. Caller owns and must free grid_out->uv and grid_out->verts */
int prc_build_regular_grid(prc_context *ctx, surface_func surface_eval_func, prc_surface_params *surf_params,
    const prc_surface_sampling_info *sampling_info_in, uint8_t orientation, prc_regular_grid *grid_out);
/* Tessellates a cone trimmed to its apex (point_loop) and one loop: a fan of triangles from the apex to
   the loop's samples. A loop that goes round the cone repeats its first sample at its end and the
   fan closes; with open_arc set the loop is an arc (a sector of the cone) and the fan stops at its
   last sample. The face goes in data->exact_geom_tess_part[geom_count].shells[shell_index].faces[face_index] */
int prc_tessellate_cone_apex_fan_face(prc_context *ctx, prc_data *data, uint32_t shell_index,
    uint32_t face_index, uint32_t geom_count, uint8_t orientation,
    surface_func surface_eval_func, prc_surface_params *surf_params,
    const prc_surface_sampling_info *sampling_info,
    const prc_loop_samples *point_loop, const prc_loop_samples *wrap_loop, int open_arc);
/* Finds the arc of a cone sector in a loop: either an open loop (returned as it is, nothing allocated) or one
   closed by a single straight jump in u at one v, returned as an open arc starting after the jump, in
   arc_out->samples and ->uv_samples (prc_free them when *allocated is set). Returns 0 if neither */
int prc_cone_sector_arc(prc_context *ctx, const prc_loop_samples *loop, prc_loop_samples *arc_out, int *allocated);
/* Splits the edges of a curved fringe triangle at their uv midpoints until each lies within tolerance of
   the surface or is no longer than min_len2 (squared, in uv), deciding per edge so neighbours stay joined,
   then centroid-splits each piece up to max_depth. Appends triangle soup to the out_ arrays (see its definition) */
int prc_split_curved_triangle_edges(prc_context *ctx, surface_func surface_eval_func, void *surf_params,
    prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2, uint32_t split_depth, double tolerance, double min_len2,
    uint32_t max_depth,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap);
/* Drops the triangles with no area in uv, keeping the others in order; returns how many are kept */
uint32_t prc_drop_zero_uv_area_triangles(const prc_vec2 *uv, uint32_t *triangles, uint32_t num_triangles);
/* Swaps the diagonals of an ear-clipped fringe towards a Delaunay triangulation in uv scaled by scale_u and
   scale_v; never swaps an edge only one triangle has. *num_swaps_out gets the number of swaps */
int prc_swap_fringe_diagonals_delaunay(prc_context *ctx, const prc_vec2 *uv, uint32_t *triangles,
    uint32_t num_triangles, double scale_u, double scale_v, uint32_t *num_swaps_out);
/* Swaps the diagonal of each fringe triangle that faces backwards in 3D with a neighbour's, where both new
   triangles face the way the surface does; sign is -1 when the triangles are written out reversed, else 1 */
int prc_swap_reversed_fringe_diagonals(prc_context *ctx, const prc_vec2 *uv, const prc_exact_geom_vertex *verts,
    uint32_t *triangles, uint32_t num_triangles, double sign, uint32_t *num_swaps_out);
/* The point nearest q on the loops that bound a trimmed face in uv (polygon loops only); 0 if none */
/* Puts fringe vertices that are almost the same point in uv on exactly the same point; returns how many moved */
uint32_t prc_weld_fringe_vertices(prc_context *ctx, prc_vec2 *verts, uint32_t num_verts, prc_vec2 lattice_origin, double step_u, double step_v, double tol_u, double tol_v);
int prc_nearest_point_on_trim_loops(uint32_t num_loops, const prc_loop_samples *loop_samples, prc_vec2 q,
    prc_vec2 *nearest);
/* Appends to the out arrays the part of uv triangle uv0 uv1 uv2 inside the trimmed region, split at
   edge midpoints down to max_depth along the boundary, with the boundary's corners moved onto the loops */
int prc_subdivide_trim_boundary_triangle(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loop_samples,
    prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2, uint32_t depth, uint32_t max_depth,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap);
/* As above, with exact_clip set (prc_exact_geom_params.trim_boundary_exact_clip) a piece one chain of loop segments
   crosses is cut out exactly */
int prc_subdivide_trim_boundary_triangle_ex(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loop_samples,
    prc_vec2 uv0, prc_vec2 uv1, prc_vec2 uv2, uint32_t depth, uint32_t max_depth,
    prc_vec2 **out_verts, uint32_t *out_num_verts, uint32_t *out_verts_cap,
    uint32_t **out_tris, uint32_t *out_num_triangles, uint32_t *out_tris_cap, uint32_t exact_clip);
int prc_tessellate_surface(prc_context *ctx, prc_data *data, uint32_t shell_index, uint32_t face_index, prc_topo_face *topo_face, uint8_t orientation, prc_nano_brep_ref_data *brep_ref_data, prc_topo_context *topo_context);

/* Surfaces prototypes */
prc_vec3 prc_evaluate_surf_torus(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_revolution(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_extrusion(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_nurbs(prc_context *ctx, void *params, double u, double v);
/* axis 0 = u, 1 = v: whether the surface closes on itself along that parameter, from the flag
   of a compressed NURBS or else from evaluating both ends of its domain */
int prc_nurbs_surface_is_closed(prc_context *ctx, prc_surf_nurbs *nurbs, int axis);
/* Maps the 3D samples of the loops of a face to the uv space of its surface, setting each loop's uv_samples
   and wind_u/wind_v. topo_face and orientation are not read. uv_samples are allocated here */
int prc_map_loops_to_surface(prc_context *ctx, prc_topo_face *topo_face, uint8_t orientation, prc_type_surf *surface, uint32_t num_loops, prc_loop_samples *loop_samples);
prc_vec3 prc_evaluate_surf_plane(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_cylinder(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_sphere(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_cone(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_fromcurves(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_offset(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_transform(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_cylindrical(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_blend02(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_blend01(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_blend03(prc_context *ctx, void *params, double u, double v);
prc_vec3 prc_evaluate_surf_ruled(prc_context *ctx, void *params, double u, double v);
int prc_get_surface_eval_func(prc_context *ctx, prc_type_surf *surface, surface_func *eval_func, void **params);
int prc_compute_surface_normal(prc_context *ctx, surface_func surface_eval_func, void *surface_params, double u, double v, double du, double dv, double start_u, double end_u, double start_v, double end_v, const prc_surface_sampling_info *sampling_info, uint8_t orientation, prc_vec3 *normal);

/* Curve prototypes */
int prc_get_curve_sample_info(prc_context *ctx, prc_ptr_curve *ptr_curve, prc_curve_sampling_info *sample_info);
int prc_sample_compressed_curve(prc_context *ctx, prc_data *data, prc_compressed_curve *curve, double curve_tolerance, prc_exact_geom_wire_data *wire_data, prc_nano_brep_compressed_data *compressed_data);
int prc_sample_compressed_curve_store_in_body(prc_context *ctx, prc_data *data, uint32_t shell_index, uint32_t face_index, prc_compressed_curve *curve, double curve_tolerance, prc_nano_brep_compressed_data *compressed_data);
int prc_sample_curve(prc_context *ctx, prc_content_wire_edge *curve, prc_exact_geom_wire_data *wire_data);
int prc_get_curve_eval_func(prc_context *ctx, prc_ptr_curve *curve, curve_func *eval_func, void **params, double *min_u, double *max_u);
int prc_get_hcg_circle_data(prc_context *ctx, prc_hcg_circle *hcg_circle, prc_hcg_circle_information *info, prc_nano_brep_compressed_data *compressed_data);

/* Ana-Iso prototypes */
int prc_tessellate_compressed_face(prc_context *ctx, prc_data *data, uint32_t shell_index, uint32_t face_index, prc_compressed_face *topo_face, prc_nano_brep_compressed_data *compressed_data);

/* Refs prototypes */
void prc_get_compressed_point(prc_context *ctx, prc_compressed_point *comp_point, prc_vec3 *vertex);
int prc_get_ptr_vertex(prc_context *ctx, prc_nano_brep_ref_data *brep_ref_data, prc_ptr_topology *ptr_topo_in, prc_vec3 *vertex);
int prc_get_compressed_curve(prc_context *ctx, prc_ref_or_compressed_curve *ref_or_comp_curve, prc_compressed_curve **comp_curve, prc_nano_brep_compressed_data *compressed_data);
int prc_get_compressed_vertex(prc_context *ctx, prc_compressed_vertex *comp_vertex, prc_vec3 *vertex, prc_nano_brep_compressed_data *compressed_data);
int prc_get_start_end_data(prc_context *ctx, prc_start_end_data *data, prc_vec3 *start, prc_vec3 *end, prc_nano_brep_compressed_data *compressed_data);
int prc_choose_loop_curve_directions(const prc_vec3 *start, const prc_vec3 *end, const uint8_t *default_reversed, uint32_t count, uint8_t *reversed_out);
/* Decode a compressed NURBS control net (net steps scaled by 100 x nurbs_tolerance;
 * rational points returned weighted). Exposed for unit tests. */
int prc_decompress_control_points(prc_context *ctx, uint32_t num_ctrl_u, uint32_t num_ctrl_v, prc_compressed_control_points *comp_cp, uint8_t is_rational, prc_compressed_weights *comp_weights, double nurbs_tolerance, prc_control_points_nurbs_surf *output_p);

/* Utility prototypes */
prc_vec3 prc_project_point_onto_surface_grid(prc_context *ctx, surface_func eval_func, void *surface_params, double min_u, double max_u, double min_v, double max_v, prc_vec3 point, uint32_t coarse_u, uint32_t coarse_v, double *out_u, double *out_v);
prc_vec3 prc_project_point_onto_surface(prc_context *ctx, surface_func eval_func, void *surface_params, double min_u, double max_u, double min_v, double max_v, prc_vec3 point, double *out_u, double *out_v);
prc_vec3 prc_refine_point_on_surface(prc_context *ctx, surface_func eval_func, void *surface_params, double min_u, double max_u, double min_v, double max_v, prc_vec3 point, double u0, double v0, double *out_u, double *out_v);
prc_vec3 prc_project_point_onto_curve(prc_context *ctx, curve_func eval_func, void *curve_params, double min_u, double max_u, prc_vec3 point);
uint32_t prc_bspline_find_span(uint32_t degree, uint32_t num_ctrl_pts, double u, const double *knots);
prc_vec3 prc_project_point_onto_line(prc_context *ctx, prc_vec3 point, prc_vec3 origin, prc_vec3 vector);
void prc_get_curve_periodicity(prc_context *ctx, prc_ptr_curve *curve, uint8_t *is_periodic, double *period);
prc_vec3 prc_exact_geom_apply_transform(prc_context *ctx, const prc_exact_geom_transform *exact_geom_trans, prc_vec3 point);
int prc_exact_geom_set_transform(prc_context *ctx, prc_exact_geom_transform *exact_geom_trans, const prc_trans_3d *prc_trans);
int prc_invert_exact_transform(prc_context *ctx, prc_exact_geom_transform *transform_in, prc_exact_geom_transform *inverse_transform_out);

/* The closest point of a plane, cylinder, sphere or torus to a point, in closed form: 1 and *out set, or 0 when the surface is of
   another type or the point is on its axis or at its centre (the closest point is then not unique) */
int prc_project_onto_blend_bound_analytic(prc_context *ctx, prc_type_surf *surf, prc_vec3 point, prc_vec3 *out);
int prc_apply_math_transform(prc_context *ctx, prc_math_fct_3d *function, prc_vec3 base_point, prc_vec3 *output);
void prc_bspline_basis_funs(uint32_t span, double u, uint32_t degree, const double *knots, double *N);

/* Joining a trimmed face's mesh to its loops (prc_exact_geom_params.trim_boundary_stitch); see
   prc_tessellation_exact_geom_stitch.c */
typedef struct prc_loop_segment_index_s prc_loop_segment_index;
/* The loops' segments in uv, searchable, with their 3D ends taken to the mesh's frame by loop_to_mesh (NULL: the
   same frame). NULL if there is no segment. */
prc_loop_segment_index *prc_loop_segment_index_new(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loops,
    const prc_exact_geom_transform *loop_to_mesh);
void prc_loop_segment_index_free(prc_context *ctx, prc_loop_segment_index *index);
/* If the uv point lies on a loop segment (to 1e-6), sets *pulled to the point at the same place along that
   segment's 3D polyline and returns 1 */
int prc_loop_segment_index_pull(const prc_loop_segment_index *index, prc_vec2 uv, prc_vec3 *pulled);
/* Undoes the pulls (pulled[v] = 1) that turn or tilt a triangle, restoring surface_positions (3 floats per
   vertex) and clearing the flag. fringe_vertices and pulled are indexed like the triangles' corners.
   Returns how many vertices were put back. */
uint32_t prc_stitch_revert_bad_pulls(prc_exact_geom_vertex *fringe_vertices, const float *surface_positions,
    uint8_t *pulled, const uint32_t *triangles, uint32_t num_triangles);
/* The normal of the surface at a uv point, for a vertex the stitch adds; a negative return means none */
typedef int (*prc_stitch_normal_func)(void *user, double u, double v, prc_vec3 *normal);
/* Makes every loop point that is not yet a vertex of the mesh one, by splitting the triangle that owns the
   boundary edge nearest to it in uv (if that edge is within max_distance of the point in 3D, and the split does
   not turn a triangle). vertex_uv holds the uv of every vertex, with room (uv_capacity) for the new ones.
   tess_data's vertices and triangles are replaced by larger arrays. */
int prc_stitch_insert_loop_points(prc_context *ctx, uint32_t num_loops, const prc_loop_samples *loops,
    const prc_exact_geom_transform *loop_to_mesh, double max_distance,
    prc_stitch_normal_func normal_at, void *normal_user,
    prc_vec2 *vertex_uv, uint32_t uv_capacity, prc_exact_geom_tess_data *tess_data, uint32_t *num_inserted);

#endif
