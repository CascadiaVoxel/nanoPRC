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

#ifndef PRC_API_H
#define PRC_API_H

#include <stdint.h>
#include <stddef.h>
#include "prc_context.h"

#ifndef PRC_DEPRECATED_PREFIX
#if defined(__GNUC__) || defined(__clang__)
#define PRC_DEPRECATED_PREFIX(msg)
#define PRC_DEPRECATED(msg) __attribute__((deprecated(msg)))
#elif defined(_MSC_VER)
#define PRC_DEPRECATED_PREFIX(msg) __declspec(deprecated(msg))
#define PRC_DEPRECATED(msg)
#else
#define PRC_DEPRECATED_PREFIX(msg)
#define PRC_DEPRECATED(msg)
#endif
#endif

#ifndef PRC_INLINE
#define PRC_INLINE inline
#endif

/**
 * @file prc_api.h
 * @brief Public C API for loading PRC/PDF content and extracting tessellation data.
 */

/** @defgroup public_api Public API
 *  @brief Public entry points for context management, loading, model tree creation,
 *  and tessellation/primitive extraction.
 *  @{
 */

#define PRC_API_ERROR_MEMORY -1
#define PRC_API_ERROR_PARAMETER -2
#define PRC_API_ERROR_PARSER -3
#define PRC_API_ERROR_UNSUPPORTED -4

/* Returned by prc_api_release_context when PRC_DEBUG_MEMORY is enabled
    and at least one allocation remains unfreed. */
#define PRC_API_MEMORY_LEAK_DETECTED 100

#define PRC_PDF_MAX_NODE_PATH 32

#define prc_api_data void *

#if defined(PRC_STATIC)
#  define PRC_EXPORT
#elif defined(_WIN32)
#  if defined(PRC_BUILDING_DLL)
#    define PRC_EXPORT __declspec(dllexport)
#  else
#    define PRC_EXPORT __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define PRC_EXPORT __attribute__((visibility("default")))
#else
#  define PRC_EXPORT
#endif

typedef enum
{
    PRC_API_TESS_UNKNOWN = 0,
    PRC_API_TESS_3D,
    PRC_API_TESS_3D_Compressed,
    PRC_API_TESS_3D_Wire,
    PRC_API_TESS_3D_Wire_Extra,
    PRC_API_TESS_MarkUp,
    PRC_API_EXACT_GEOM
} prc_api_tess_type_t;

/* prc_api_test_type_t was a typo for prc_api_tess_type_t. Kept as an alias so
   any existing caller code still compiles, with a warning steering it to the
   corrected name. Both PRC_DEPRECATED_PREFIX and PRC_DEPRECATED are used
   because GCC/Clang and MSVC require the annotation in different positions
   on a typedef */
typedef PRC_DEPRECATED_PREFIX("use prc_api_tess_type_t") prc_api_tess_type_t prc_api_test_type_t
    PRC_DEPRECATED("use prc_api_tess_type_t");

typedef enum
{
    PRC_API_INTEGER_ATTRIBUTE = 1,
    PRC_API_DOUBLE_ATTRIBUTE,
    PRC_API_VALUE_SECS_INTEGER_ATTRIBUTE,
    PRC_API_STRING_ATTRIBUTE,
    PRC_API_VALUE_TIME_ATTRIBUTE
} prc_api_attribute_type_t;

typedef enum
{
    PRC_API_NODE_UNKNOWN = 0,
    PRC_API_NODE_PRODUCT,
    PRC_API_NODE_PART,
    PRC_API_NODE_PRODUCT_WITH_PART,
    PRC_API_NODE_MARKUP
} prc_api_node_type_t;

typedef enum
{
    PRC_API_TRIANGLES = 0,
    PRC_API_FAN,
    PRC_API_STRIP,
    PRC_API_LINE,
    PRC_API_LINE_STRIP,
    PRC_API_LINE_LOOP
} prc_api_graphic_type_t;

typedef enum
{
    PRC_API_TEXT_NO_MODE = -1,
    PRC_API_TEXT_FACE_VIEW_MODE = 0,
    PRC_API_TEXT_FRAME_DRAW_MODE = 1,
    PRC_API_TEXT_FIXED_SIZE_MODE = 2
} prc_api_text_block_mode_t;

typedef enum {
    PRC_API_PROJ_ORTHO = 0,
    PRC_API_PROJ_PERSPECTIVE = 1
} prc_api_projection_t;

typedef enum {
    PRC_API_PROJ_CLIP_ANF = 0, /* Automatic near far (default) */
    PRC_API_PROJ_CLIP_XNF = 1  /* Explicit near far */
} prc_api_projection_clip_t;

typedef enum {
    PRC_API_PROJ_SCALE_W = 0, /* Default */
    PRC_API_PROJ_SCALE_H = 1,
    PRC_API_PROJ_SCALE_MIN = 2,
    PRC_API_PROJ_SCALE_MAX = 3,
    PRC_API_PROJ_SCALE_ABSOLUTE = 4
} prc_api_proj_scale_name_t;

typedef enum {
    PRC_API_RM_SOLID = 0,
    PRC_API_RM_SOLID_WIREFRAME = 1,
    PRC_API_RM_TRANSPARENT = 2,
    PRC_API_RM_TRANSPARENT_WIREFRAME = 3,
    PRC_API_RM_BOUNDING_BOX = 4,
    PRC_API_RM_TRANSPARENT_BOUNDING_BOX = 5,
    PRC_API_RM_TRANSPARENT_BOUNDING_BOX_OUTLINE = 6,
    PRC_API_RM_WIREFRAME = 7,
    PRC_API_RM_SHADED_WIREFRAME = 8,
    PRC_API_RM_HIDDEN_WIREFRAME = 9,
    PRC_API_RM_VERTICES = 10,
    PRC_API_RM_SHADED_VERTICES = 11,
    PRC_API_RM_ILLUSTRATION = 12,
    PRC_API_RM_SOLID_OUTLINE = 13,
    PRC_API_RM_SHADED_ILLUSTRATION = 14
} prc_api_render_modes_t;

typedef enum
{
    PRC_API_LIGHT_ARTWORK = 0,
    PRC_API_LIGHT_NONE = 1,
    PRC_API_LIGHT_WHITE = 2,
    PRC_API_LIGHT_DAY = 3,
    PRC_API_LIGHT_NIGHT = 4,
    PRC_API_LIGHT_HARD = 5,
    PRC_API_LIGHT_PRIMARY = 6,
    PRC_API_LIGHT_BLUE = 7,
    PRC_API_LIGHT_RED = 8,
    PRC_API_LIGHT_GREEN = 9,
    PRC_API_LIGHT_CUBE = 10,
    PRC_API_LIGHT_CAD = 11,
    PRC_API_LIGHT_HEADLAMP = 12
} prc_api_lighting_scheme_t;

typedef enum {
    PRC_API_TYPE_ENUM,
    PRC_API_TYPE_DOUBLE
} prc_api_persepective_scale_t;

typedef struct prc_api_material_s
{
    float emissive[3];
    float diffuse[3];
    float specular[3];
    float ambient[3];
    float shininess;
    float emissive_alpha;
    float diffuse_alpha;
    float specular_alpha;
    float ambient_alpha;
} prc_api_material;

typedef struct prc_api_vertex_s
{
    float position[3];
    float normal[3];
    float color[4];
    float uv[2];
    uint8_t normal_set; /* 0 = not set, 1 = set */
    uint8_t uv_set;     /* 0 = not set, 1 = set */

    /* These are values that will only be used in the compressed tessellation
       case as triangles can have individual styles. */
    uint8_t tri_has_material;
    int32_t style_index; /* Biased index for when we are finding and splitting vertices */
    int32_t style_file_index; /* File index for when we are finding and splitting vertices */
    float diffuse[3]; /* This will be used for the diffuse color if there is a style */
    float tint[3];    /* The ambient colour if there is a style: a material's ambient, or a colour style's colour, as the face's material gives it */
    float specular[3]; /* This will be used for the specular color if there is a style */
    float emissive[3]; /* This will be used for the emissive color if there is a style */
    float shininess; /* This will be used for the shininess if there is a style */
    float alpha;
} prc_api_vertex;

/* These structures contain all the information that a PDF view structure may contain. It
   is up to the application to allocate and memory manage these views as well
   as any cross section structure and node array structures that may exist. The
   application can query the view to get the number of cross sections and the
   number of node arrays. For strings that are internal to the view (e.g. external_name)
   and the node array entries, the API will hand back the actual strings. It will
   be up to the application to replace those with its own allocations as these
   will be released when the api data is released. */
typedef struct prc_api_projection_s
{
    prc_api_projection_t projection_type; /* Required O for orthographic and P for perspective */
    prc_api_projection_clip_t clip_style; /* Optional XNF explicit near/far ANF automatic near far (default) */
    uint8_t has_far_clip_dist; /* Optional only if XNF above. If absent no far clipping occurs */
    double far_clip_dist; /* Optional only if XNF above. If absent no far clipping occurs */
    double near_clip_dist; /* If orthographic value must be non-negative and default is 0.  If persective must be positive and is required */
    uint8_t has_fov; /* Required for perspective */
    double fov; /* Required for perspective */
    uint8_t has_ortho_scale; /* Optional only for orthographic. If absent default is 1 */
    double ortho_scale; /* Default is 1 */
    uint8_t has_perspec_scale; /* Optional only for perspective. If absent default is 1 */
    prc_api_persepective_scale_t ps_type;
    union
    {
        double dble_val; /* diameter of the circle at the intersection of the near plane and the FOV cone. Is either a positive number, or a name
                                 of W (width), H (height), Min (min of W and H), Max (max of W and H) of the annotations 3D view box */
        prc_api_proj_scale_name_t enum_val;
    } perspec_scale;
    uint8_t has_overall_binding; /* Optional. If absent default is no scaling */
    prc_api_proj_scale_name_t overall_binding; /* W, H, Min, Max, Absolute (default) no scaling in that case */

} prc_api_projection;

typedef struct prc_api_render_mode_s
{
    prc_api_render_modes_t subtype;
    double auxillary_color[3];
    uint8_t face_color_use_background; /* Default true */
    double face_color[3]; /* If not using BG */
    double opacity;  /* Default is 0.5?? */
    double crease_value;  /* Default 45 degrees ?? */
} prc_api_render_mode;

typedef struct prc_api_cross_section_s
{
    double center_of_rotation[3];
    double orientation_of_cutting_plane[3];
    uint8_t orientation_null_mask; /* To identify location of null in cutting plane */
    double opacity;
    double plane_color[3];
    uint8_t visibility;
    double intersection_color[3];
} prc_api_cross_section;

typedef struct prc_api_node_array_s
{
    char *name;
    double opacity;
    uint8_t visible;
    uint8_t has_transform;
    double transform[12];
} prc_api_node_array;

typedef struct prc_api_lighting_scheme_s
{
    prc_api_lighting_scheme_t subtype;
    uint8_t has_ambient;
    double ambient_color[3];
    uint8_t num_sources;
    double *source_color;
    double *source_direction;
} prc_api_lighting_scheme;

typedef struct prc_api_view_s
{
    char *external_name;
    char *internal_name;
    double camera_to_world_matrix[12];
    uint8_t has_background_color;
    double background_color[3];
    double center_orbit_z;
    uint8_t has_projection;
    prc_api_projection projection;
    uint8_t has_render_mode;
    prc_api_render_mode render_mode;
    uint8_t has_lighting;
    prc_api_lighting_scheme lighting;
    uint32_t num_cross_sections;
    prc_api_cross_section *cross_sections;
    uint32_t node_array_size;
    prc_api_node_array *node_array;
    uint8_t node_array_return;
} prc_api_view;

typedef struct prc_pdf_node_path_s
{
    uint32_t fs_uid[4];
    uint32_t entity_ids[PRC_PDF_MAX_NODE_PATH];
    uint8_t  depth;
    uint8_t  valid;
} prc_pdf_node_path;

/** @brief What a texture layer does, as prc_api_texture kind.

    Read from the texture definition's mapping attributes. A texture that
    states none is diffuse. Any other attribute, or more than one at once,
    reads as OTHER, and mapping_attributes then holds the bits. */
typedef enum
{
    /** Colours the surface. */
    PRC_API_TEXTURE_KIND_DIFFUSE = 0,
    /** Says how opaque the surface is; real files use greyscale images. */
    PRC_API_TEXTURE_KIND_OPACITY = 1,
    /** An environment image reflected by the surface. */
    PRC_API_TEXTURE_KIND_SPHERICAL_REFLECTION = 2,
    /** Anything else: see mapping_attributes. */
    PRC_API_TEXTURE_KIND_OTHER = 3
} prc_api_texture_kind;

typedef struct prc_api_texture_s
{
    uint32_t height;
    uint32_t width;
    uint32_t num_channels;
    uint8_t has_transform;
    double transform[9];
    unsigned char *data;
    /** A prc_api_texture_kind value. */
    uint32_t kind;
    /** The texture definition's mapping attribute bits as stored: diffuse
        0x1, bump 0x2, opacity 0x4, spherical reflection 0x8, cubical
        reflection 0x10, refraction 0x20, specular 0x40, ambient 0x80,
        emission 0x100. 0 if the file states none. */
    uint32_t mapping_attributes;
    /** How strongly the layer applies, as stored; 1 if the file gives none. */
    double intensity;
    /** The components the layer applies to: red 0x1, green 0x2, blue 0x4,
        alpha 0x8. 0xF if the file gives none. */
    uint8_t components;
    /** How the image repeats outside 0..1, along u and along v, as the file
        stores it (Table "Texture wrapping mode"): 0 unknown (the application
        chooses; a viewer should repeat), 1 repeat, 2 clamp to border (outside
        0..1 the surface shows its own colour, not the image), 3 clamp, 4 clamp
        to edge, 5 mirrored repeat. */
    uint32_t wrap_u;
    uint32_t wrap_v;
    /** How many layers follow this one. A renderer combines them in order
        after it; prc_api_get_texture_layer fetches each. */
    uint32_t num_layers;
    /** Internal to the library. */
    const void *reserved;
} prc_api_texture;

typedef struct prc_api_tess_vertex_buffer_s
{
    size_t num_vertices;
    size_t capacity;
    prc_api_vertex *vertices;
} prc_api_tess_vertex_buffer;

/* The default style.  reserved has the details for the actual face */
typedef struct prc_api_face_s
{
    uint8_t is_exact_geom_wire;
    size_t num_graphic_primitives;
    uint8_t is_material;
    uint8_t has_transparency;
    uint8_t is_texture;
    prc_api_texture texture;
    prc_api_material material;
    uint8_t vertices_have_style;
    /* 1 if the file stores a colour for each vertex. The reader puts it in
       each vertex's color, except on a plain face with texture coordinates,
       where color is white. 0 if the file stores none: color then holds a
       default, which is white, or the colour of the face's style on a plain
       face with no material, or 0 on a compressed face whose vertices carry
       their own style (vertices_have_style). For a compressed tessellation
       it is the same for every face. */
    uint8_t has_vertex_colors;
    uint8_t face_has_single_style;
    uint32_t single_style_index; /* Only valid if face_has_single_style */
    prc_api_tess_vertex_buffer face_vertices; /* Only valid in the PRC_API_TESS_3D case */
    void *reserved;
    uint8_t disable_face;
} prc_api_face;

typedef struct prc_api_shell_s
{
    size_t num_faces;
    prc_api_face *shell_faces;
} prc_api_shell;

typedef struct prc_api_transform_s
{
    double matrix[16];
    uint8_t is_identity;
} prc_api_transform;

typedef struct prc_api_text_primitive_s
{
    char *text;
    double text_height;
    double text_width;
    double origin[3];
    unsigned char *font;
    double color[4];
    prc_api_text_block_mode_t mode;
    /** In a Frame Draw block (mode PRC_API_TEXT_FRAME_DRAW_MODE) the label is placed on the screen: origin is
        the 3D point it is anchored to, screen_offset is where the text starts from that point's projection,
        in pixels (x to the right, y up), and screen_scale scales text_width and text_height to pixels.
        In any other mode screen_offset is 0 and screen_scale is 1. */
    double screen_offset[2];
    double screen_scale;
} prc_api_text_primitive;

/** The block a markup line primitive was stored in. */
typedef struct prc_api_markup_block_s
{
    /** PRC_API_TEXT_NO_MODE when the line is in no block: its vertices are model coordinates. In a Frame Draw
        block the line's vertices are pixel offsets (x, y; z is 0) from the projection of origin. */
    prc_api_text_block_mode_t mode;
    /** The origin of the block's coordinate system. 0 when mode is PRC_API_TEXT_NO_MODE. */
    double origin[3];
} prc_api_markup_block;

/* A tessellation can have a material associated with it. But if the tessellation
   has faces, the material associated with the face, will contain the material
   that should be used with that face. Wires (e.g. lines) do not have faces but
   their color can be defined by a material. Also, it turns out that we can
   have different realizations of the same tessellation with different styles */
typedef struct prc_api_tess_s
{
    prc_api_tess_type_t type;
    uint8_t has_transparency;
    size_t num_faces;
    size_t num_shells;
    size_t num_line_primitives;
    size_t num_text_primitives;
    prc_api_shell *shells;
    prc_api_text_primitive *text_primitives;
    prc_api_face *tess_faces;
    prc_api_tess_vertex_buffer tess_vertices;
    /** 1 once bounding_box_min/max hold the box of the tessellation's
        vertices, which prc_api_get_tessellation_vertices finds when it first
        fetches them. 0 before that, and for a tessellation with no vertices
        (a compressed tessellation with no triangulated data, a markup with
        only text); its box is then all zeros and bounds nothing, so leave it
        out of any box built from several tessellations. */
    uint8_t bound_box_initialized;
    double bounding_box_min[3];
    double bounding_box_max[3];
    const char *name;
    int tess_index;
    int part_index;
    int product_index;
    int mark_up_index;
    uint8_t is_material;
    prc_api_material tess_material;
    void *reserved;
    void *style_leaf;
} prc_api_tess;

typedef struct prc_api_inherited_style_s
{
    uint8_t has_inheritance;
    uint32_t inherited_file_index;
    uint32_t inherited_value;
} prc_api_inherited_style;

typedef struct prc_api_entity_ref_s
{
    uint32_t biased_layer_index;
    uint32_t biased_index_of_line_style;
    uint8_t behavior_bit_field1;
    uint8_t behavior_bit_field2;
    uint32_t file_index;
    /** The entity reference's local coordinate system, an index into the
        coordinate systems of file structure file_index, biased by 1; 0 for
        none. prc_api_get_item_placement applies it. */
    uint32_t biased_local_coordinate_index;
} prc_api_entity_ref;

typedef struct prc_api_attribute_entry_s prc_api_attribute_entry;
struct prc_api_attribute_entry_s
{
    char *entry_title; /* Have not seen this set to anything other than NULL. This would be if the base_attribute had multiple entries */
    prc_api_attribute_type_t type;

    union
    {
        int value_integer;
        double value_double;
        uint32_t value_secs_integer;
        char *value_string;
        uint64_t value_time;
    };
};

typedef struct prc_api_attribute_base_s prc_api_attribute_base;
struct prc_api_attribute_base_s
{
    char *attribute_base_title;
    size_t num_attributes; /* This is almost always 1. */
    prc_api_attribute_entry *attributes;
};

typedef struct prc_api_attributes_s prc_api_attributes;
struct prc_api_attributes_s
{
    uint32_t num_base_attributes;
    prc_api_attribute_base *base_attributes;
};

/* A rep item can have a rep item. For example, an RI SET type has rep items.
   We will just treat all of these as a type of part as it simplifies the code
   */
typedef struct prc_api_part_s prc_api_part;
typedef struct prc_api_object_style_s prc_api_object_style;
struct prc_api_part_s
{
    char *name;
    uint8_t name_same_as_product;
    prc_api_tess *tess;
    prc_api_tess *tess_line;
    uint32_t biased_tess_index;
    uint32_t biased_topo_contex_index;
    uint32_t biased_body_index;
    uint32_t tess_file_index;
    uint32_t biased_style_index;
    uint32_t biased_layer_index;
    uint8_t behavior_bit_field1;
    uint8_t behavior_bit_field2;
    /** 1 if the file gives this representation item behaviour bits of its
        own (see prc_api_product.behavior_is_set), 0 if it does not. Always 0
        for a part definition, whose behaviour bits are not read. */
    uint8_t behavior_is_set;
    /** The local coordinate system that places this part or representation
        item, as an index into the coordinate systems of file structure
        tess_file_index, biased by 1; 0 for none.
        prc_api_get_local_coordinate_system gives its matrix. */
    uint32_t biased_local_coordinate_index;
    size_t num_rep_items;
    prc_api_part *rep_items;
    uint8_t has_inherited_style;
    prc_api_inherited_style color;
    prc_api_inherited_style transparency;
    /** This part's tessellation in the API's numbering: the index to pass to
        prc_api_initialize_tessellation, prc_api_get_number_faces and
        prc_api_get_tessellation_vertices. Only meaningful when
        biased_tess_index > 0. It is not biased_tess_index - 1, which numbers
        the file's tessellations: the API gives each part that draws a file
        tessellation an entry of its own, so where parts share a file
        tessellation (instances of one component, say) the two numberings
        drift apart from the first shared one on. */
    uint32_t part_detail_index;
    uint8_t has_entity_ref;
    prc_api_entity_ref entity_ref;
    prc_api_object_style *RI_item_style_node; /* This is a pointer to the RI style tree leaf. We can traverse this backwards to get everything */
    prc_api_attributes attributes;
    /** 1 if this part or representation item is shown, 0 if it is hidden or
        removed, as worked out by prc_api_create_model_tree from the
        behaviour fields along its path from the root (see
        prc_api_product.visible). */
    uint8_t visible;
    prc_pdf_node_path node_path; /* Used for associating object with PDF NA tag */
};

typedef struct prc_api_markup_s
{
    char *name;
    prc_pdf_node_path node_path; /* Used for associating markup with PDF NA tag */
    prc_api_tess *tess;
    uint32_t biased_tess_index;
    uint32_t biased_style_index;
    uint32_t file_index;
    /** The markup's graphics behaviour, as stored: the low and high bytes of
        its behaviour field, as for prc_api_part (0x01 in behavior_bit_field1
        is PRC_GRAPHICS_Show). */
    uint8_t behavior_bit_field1;
    uint8_t behavior_bit_field2;
    /** 1 if the file gives this markup behaviour bits of its own (see
        prc_api_product.behavior_is_set). */
    uint8_t behavior_is_set;
    /** 1 if this markup is shown, 0 if it is hidden or removed, as worked out
        by prc_api_create_model_tree from the behaviour fields along its path
        from the root, as for prc_api_part.visible. A markup whose own Show bit
        is clear and which takes its visibility from its parent is hidden unless
        an ancestor shows it: the Pump Maintenance Manual's part-name labels are
        such markups, and Adobe Acrobat does not draw them. */
    uint8_t visible;
} prc_api_markup;

typedef struct prc_api_product_s prc_api_product;
struct prc_api_product_s
{
    uint8_t is_model;
    prc_api_node_type_t type;
    size_t num_children;
    prc_api_product *children;
    /** 1 if location holds a real (non-identity) transform, 0 if this node
        has no placement transform (equivalent to identity). */
    uint8_t location_set;
    /** This node's own placement transform, relative to its PARENT node --
        NOT a world/global transform. To get a node's world transform,
        walk the tree from the root, accumulating each node's location into
        a running transform via prc_api_update_transform (start the
        accumulator at identity, e.g. via prc_api_set_transform_identity),
        then apply the result to that node's own geometry (its part's
        rep-items) via prc_api_transform_point. Only meaningful when
        location_set is 1; otherwise treat as identity. */
    prc_api_transform location;
    char *name;
    /** The product occurrence's graphics behaviour, as stored: the low and
        high bytes of its behaviour field, as for prc_api_part. 0x01 in
        behavior_bit_field1 is PRC_GRAPHICS_Show; 0x20 in behavior_bit_field2
        is PRC_GRAPHICS_Removed (0x2000), a product that has been removed and
        no longer appears, which Adobe Acrobat does not draw. 0 for nodes that
        are not product occurrences. */
    uint8_t behavior_bit_field1;
    uint8_t behavior_bit_field2;
    /** 1 if the file gives this node behaviour bits of its own: a graphics
        record written for it, or one written earlier in the same tree
        section that it reuses (same_graphics). 0 if the bits are still the
        section's starting value, which ISO 14739-1 clause 4.4 "Current data
        values" gives as -1 and no entity has written; behavior_bit_field1
        and behavior_bit_field2 then read 0. Also 0 for nodes that are not
        product occurrences. */
    uint8_t behavior_is_set;
    /** 1 if this node is shown, 0 if it is hidden or removed: the graphics
        behaviour resolved along the path from the root, as Adobe Acrobat
        resolves it, so a renderer need not. Set by prc_api_create_model_tree
        for products, and for their parts and representation items
        (prc_api_part.visible).

        ISO 14739-1, 7.2.4.2 "GraphicsContent" and Table 34
        "behavior_bit_field": where nodes on the path set ChildHeritShow
        (0x0002), the lowest of them gives the value, its Show bit (0x0001);
        otherwise, where nodes set ParentHeritShow (0x0004), the highest of
        them gives it; a node with ChildHeritShow ignores its own
        ParentHeritShow. Where no node on the path sets either, a
        representation item's own Show bit gives the value, while a product
        occurrence or part is shown whatever its own Show bit, as Adobe
        Acrobat draws them. A node whose behaviour is not set
        (behavior_is_set 0) counts as Show set with neither flag: Acrobat
        draws it, and many files leave most nodes at the starting value.
        Removed (0x2000) anywhere on the path hides the node.

        This is the default visibility. A PDF 3D view can set the visibility
        of nodes for itself, which is not applied here. */
    uint8_t visible;
    prc_api_part *part;
    uint32_t num_markups;
    prc_api_markup *markup;
    int32_t file_index;
    prc_api_attributes attributes;
    prc_pdf_node_path node_path; /* Used for associating object with PDF NA tag */
    void *reserved;
};

typedef struct prc_api_graphic_primitive_s
{
    prc_api_graphic_type_t type;
    size_t num_indices;
    uint32_t *indices;
} prc_api_graphic_primitive;

/**
 * @brief Kind of model-tree node matched by prc_api_find_node_by_pdf_name.
 */
typedef enum
{
    PRC_API_PDF_MATCH_NONE = 0,
    PRC_API_PDF_MATCH_PRODUCT = 1,
    PRC_API_PDF_MATCH_PART = 2,
    PRC_API_PDF_MATCH_MARKUP = 3
} prc_api_pdf_match_kind_t;

/**
 * @brief Result of resolving a PDF 3DView /NA entry (/N string) against a
 *        nanoPRC model tree.
 */
typedef struct prc_api_pdf_node_match_s
{
    prc_api_pdf_match_kind_t kind;
    prc_api_product *product; /**< Matched product (or owning product for part/markup). */
    prc_api_part *part;       /**< Matched representation item when kind == PRC_API_PDF_MATCH_PART. */
    prc_api_markup *markup;   /**< Matched markup when kind == PRC_API_PDF_MATCH_MARKUP. */
} prc_api_pdf_node_match;

typedef enum
{
    PRC_API_SCENE_ITEM_PART = 0,       /**< Part or nested representation item (mesh or wire) */
    PRC_API_SCENE_ITEM_EXTRA_WIRE = 1, /**< Companion crease/edge wire (PRC_API_TESS_3D_Wire_Extra) */
    PRC_API_SCENE_ITEM_MARKUP = 2      /**< PMI / markup annotation (PRC_API_TESS_MarkUp) */
} prc_api_scene_item_kind_t;

typedef struct prc_api_scene_instance_s
{
    prc_api_scene_item_kind_t kind;

    /** Owning product node in the model tree. */
    const prc_api_product *product;
    /** Owning part / representation item (NULL for MARKUP). */
    const prc_api_part *part;
    /** Owning markup (non-NULL only when kind == PRC_API_SCENE_ITEM_MARKUP). */
    const prc_api_markup *markup;

    /** Ready-to-read tessellation (vertices/faces/primitives already populated). */
    const prc_api_tess *tess;

    /** Final accumulated column-major 4x4 world transform (product chain * item placement). */
    prc_api_transform world_transform;

    /** 1 if visible by default (not removed and not hidden), 0 if hidden or removed. */
    uint8_t visible;
    /** 1 if this node or an ancestor has PRC_GRAPHICS_Removed (0x2000) set. */
    uint8_t is_removed;

    /** World-space axis-aligned bounding box of this instance (valid when has_bounds == 1). */
    uint8_t has_bounds;
    double world_bbox_min[3];
    double world_bbox_max[3];

    /** PDF 3DView /NA node paths for view-override matching. */
    prc_pdf_node_path node_path;
    prc_pdf_node_path parent_product_path;
} prc_api_scene_instance;

/** Return 0 to continue walking, or non-zero to stop early. */
typedef int (*prc_api_scene_visit_fn)(
    prc_context *ctx,
    prc_api_data data,
    const prc_api_scene_instance *instance,
    void *user_data);

typedef struct prc_api_walk_options_s
{
    uint8_t include_hidden;      /**< 1 to visit hidden/removed nodes (with visible == 0); 0 to skip. */
    uint8_t include_extra_wires; /**< 1 to emit PRC_API_SCENE_ITEM_EXTRA_WIRE companions. */
    uint8_t include_markups;     /**< 1 to emit PRC_API_SCENE_ITEM_MARKUP entries. */
    uint8_t exact_geom_only;     /**< Passed through to prc_api_get_number_tessellations. */
} prc_api_walk_options;

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @brief The version of the nanoPRC library that was built, as a string.
 *
 * The same string as PRC_VERSION in the generated prc_version.h: `git
 * describe` of the nanoPRC checkout without its leading "v", such as
 * "0.2.0" on a release tag or "0.2.0-5-g1a2b3c4" after one; a commit hash
 * where no release tag is reachable; with "-dirty" for a build with
 * uncommitted changes. Unlike PRC_VERSION, which a program sees as it was
 * when the program was compiled, this reports the library actually loaded.
 * It is not a PRC format version.
 *
 * @return A static, NUL-terminated string; never NULL, and not to be freed.
 */
PRC_EXPORT const char *prc_api_get_version(void);

/**
 * @brief Create a new API context.
 *
 * @param hooks Optional allocation/logging hooks; pass NULL for defaults.
 * @return A valid context pointer on success, or NULL on failure.
 */
PRC_EXPORT prc_context *prc_api_new_context(const prc_hooks *hooks);

/**
 * @brief Release a context and all resources owned by it.
 *
 * @param ctx Context returned by prc_api_new_context.
 * @return 0 on success. May return PRC_API_MEMORY_LEAK_DETECTED when leak
 * detection is enabled and unreleased allocations remain.
 */
PRC_EXPORT int prc_api_release_context(prc_context *ctx);

/**
 * @brief Print and clear the current context error stack.
 *
 * @param ctx Active API context.
 */
PRC_EXPORT void prc_api_print_error_stack(prc_context *ctx);

/**
 * @brief Open input contents (PRC or supported container) and prepare API data.
 *
 * @param ctx Active API context.
 * @param infile Input file path.
 * @return Opaque API data handle on success, NULL on failure.
 */
PRC_EXPORT prc_api_data prc_api_open_contents(prc_context *ctx, const char *infile);

/**
 * @brief Open input contents (PRC or supported PDF container) from a memory buffer.
 *
 * The caller retains ownership of @p buf and may free or reuse it after this
 * call returns.
 *
 * @param ctx  Active API context.
 * @param buf  Pointer to raw .prc or .pdf bytes in memory.
 * @param size Length of @p buf in bytes.
 * @return Opaque API data handle on success, NULL on failure (see
 *         prc_api_print_error_stack for details).
 */
PRC_EXPORT prc_api_data prc_api_open_buffer(prc_context *ctx, const uint8_t *buf, size_t size);

/**
 * @brief Whether the opened PRC was written by nanoPRC.
 *
 * nanoPRC's writer puts its own application identifier in the PRC header's
 * unique_id_application, the field the format provides for naming the
 * application that wrote a file. Its 16 bytes are the ASCII text "nanoPRC"
 * followed by nine zero bytes. nanoPRC also writes a non-text provenance tag
 * in the header's unique_id_file. This reports whether the main header
 * carries either: the text identifier, or, if that has been edited away,
 * the tag. Files nanoPRC wrote before either was added are not recognised.
 *
 * @param ctx Active API context.
 * @param data Data handle returned by prc_api_open_contents.
 * @return 1 if the header names nanoPRC, 0 if not or if data is NULL.
 */
PRC_EXPORT int prc_api_written_by_nanoprc(prc_context *ctx, prc_api_data data);

/**
 * @brief Release API data and optional tessellation/model-tree allocations.
 *
 * Frees what the library allocated inside each tessellation passed in (its
 * vertices, primitives, textures and so on), and the model tree. It does
 * not free the arrays the caller allocated: each tessellation's tess_faces
 * array and the tessellation arrays themselves (tess, line_tess,
 * exact_tess). It reads them while it works, so free them after this call,
 * with the allocator that made them.
 *
 * @param ctx Active API context.
 * @param data Data handle returned by prc_api_open_contents.
 * @param tess Optional tessellation array previously allocated by caller.
 * @param num_tess Number of entries in tess.
 * @param line_tess Optional line tessellation array previously allocated by caller.
 * @param num_line_tess Number of entries in line_tess.
 * @param exact_tess Optional exact-geometry tessellation array previously allocated by caller.
 * @param num_exact_tess Number of entries in exact_tess.
 * @param product_tree Optional model tree previously allocated by caller.
 */
PRC_EXPORT void prc_api_release_data(prc_context *ctx, prc_api_data data, prc_api_tess *tess, uint32_t num_tess, prc_api_tess *line_tess, uint32_t num_line_tess, prc_api_tess *exact_tess, uint32_t num_exact_tess, prc_api_product *product_tree);

/**
 * @brief Print an API product tree for diagnostics.
 *
 * @param ctx Active API context.
 * @param product Product subtree root to print.
 * @param level Initial indentation level.
 */
PRC_EXPORT void prc_api_print_tree(prc_context *ctx, prc_api_product *product, int level);

/**
 * @brief Return number of stored camera views.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @return Number of views in the data set.
 */
PRC_EXPORT uint32_t prc_api_get_number_of_view(prc_context *ctx, prc_api_data data);

/**
 * @brief Fetch view metadata and transform for one view index.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param view_index Zero-based view index.
 * @param view_data prc_api_view type data.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_get_view(prc_context *ctx, prc_api_data data, uint32_t view_index, prc_api_view *view_data);

/**
 * @brief Get the type of tessellation from the parsed PRC data
 * 
 * @param ctx           Active API context.
 * @param data          Data handle from prc_api_open_contents.
 * @param tess_index    Index of tessellation.
 * @return              Type of tessellation (PRC_API_TESS_3D, PRC_API_TESS_3D_Compressed, etc.)
 */
PRC_EXPORT prc_api_tess_type_t prc_api_get_tessellation_type(prc_context *ctx, prc_api_data data, uint32_t tess_index);

/**
 * @brief Set a transform structure to identity.
 *
 * @param ctx Active API context.
 * @param transform Transform object to initialize.
 */
PRC_EXPORT void prc_api_set_transform_identity(prc_context *ctx, prc_api_transform *transform);

/**
 * @brief Concatenate/apply a new transform into an existing transform.
 *
 * Column-major 4x4 composition: concate_transform = concate_transform *
 * new_transform. For a caller walking prc_api_product's tree root-to-leaf
 * and accumulating each node's own LOCAL (parent-relative) prc_api_product::
 * location into a running world transform, pass the running world transform
 * as concate_transform and the current node's own location as new_transform
 * -- the result is the correct world transform for that node (and, applied
 * via prc_api_transform_point, for any of its own rep-item geometry).
 *
 * @param ctx Active API context.
 * @param concate_transform In/out accumulated transform.
 * @param new_transform Transform to apply.
 */
PRC_EXPORT void prc_api_update_transform(prc_context *ctx, prc_api_transform *concate_transform, prc_api_transform *new_transform);

/**
 * @brief The matrix of a part's or representation item's local coordinate system.
 *
 * A part or representation item whose biased_local_coordinate_index is not 0
 * is placed by that coordinate system: its geometry is given in the
 * coordinate system's frame, and the matrix takes it into the frame of the
 * product that holds it, so the product's world transform applies after it.
 * The vertices nanoPRC returns for the item's tessellation are in the
 * coordinate system's frame; the matrix is not applied to them.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param file_index The item's tess_file_index.
 * @param biased_index The item's biased_local_coordinate_index.
 * @param transform Receives the matrix, column-major as prc_api_product::location.
 * @return 0 on success; PRC_API_ERROR_PARAMETER when the file structure has no
 *         such coordinate system (including biased_index 0).
 */
PRC_EXPORT int prc_api_get_local_coordinate_system(prc_context *ctx, prc_api_data data, uint32_t file_index,
    uint32_t biased_index, prc_api_transform *transform);

/**
 * @brief The whole placement of a part or representation item within its parent's frame.
 *
 * The item's geometry is given in the frame of a local coordinate system.
 * When an entity reference names the item and has a local coordinate system
 * of its own (entity_ref.biased_local_coordinate_index), that system places
 * the item and replaces the item's own (biased_local_coordinate_index); the
 * two are not applied one after the other. Otherwise the item's own system
 * places it. With neither, the transform is the identity. The product's
 * world transform applies after it. The vertices nanoPRC returns are not
 * transformed by it.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param item The part or representation item.
 * @param transform Receives the matrix, column-major as prc_api_product::location.
 * @return 0 on success; PRC_API_ERROR_PARAMETER when a coordinate system the
 *         item names does not exist (the transform is then the identity).
 */
PRC_EXPORT int prc_api_get_item_placement(prc_context *ctx, prc_api_data data, const prc_api_part *item,
    prc_api_transform *transform);

/**
 * @brief Apply a (column-major, affine) transform to a 3D point.
 *
 * out may alias in. If transform is NULL or transform->is_identity, out is
 * simply set to in (cheap, no matrix math).
 *
 * @param transform Transform to apply, or NULL for identity.
 * @param in Input point (world/parent space is up to the caller's own
 *           accumulated transform -- this function only applies the ONE
 *           transform passed in).
 * @param out Output point, in[3] transformed by transform.
 */
PRC_EXPORT void prc_api_transform_point(const prc_api_transform *transform, const double in[3], double out[3]);

/**
 * @brief Get tessellation pointer for a part representation item.
 *
 * @param ctx Active API context.
 * @param part Part object.
 * @param rep_item_index Representation-item index.
 * @return Tessellation pointer, or NULL when unavailable.
 */
PRC_EXPORT prc_api_tess *prc_api_get_ri_tessellation(prc_context *ctx, prc_api_part *part, uint32_t rep_item_index);

/**
 * @brief Get optional extra wire tessellation pointer for a representation item.
 *
 * @param ctx Active API context.
 * @param part Part object.
 * @param rep_item_index Representation-item index.
 * @return Extra wire tessellation pointer, or NULL when unavailable.
 */
PRC_EXPORT prc_api_tess *prc_api_get_ri_line_tessellation(prc_context *ctx, prc_api_part *part, uint32_t rep_item_index);

/**
 * @brief Get a model-level tessellation associated with a product node.
 *
 * @param ctx Active API context.
 * @param parent Product node.
 * @return Tessellation pointer, or NULL when unavailable.
 */
PRC_EXPORT prc_api_tess* prc_api_get_model_tessellation(prc_context* ctx, prc_api_product *parent);

/**
 * @brief Get markup tessellation by index.
 *
 * @param ctx Active API context.
 * @param product Product node containing markups.
 * @param markup_index Markup index.
 * @return Markup tessellation pointer, or NULL when unavailable.
 */
PRC_EXPORT prc_api_tess* prc_api_get_markup_tessellation(prc_context *ctx, prc_api_product *product, uint32_t markup_index);

/**
 * @brief Check whether a model item corresponds to a part.
 *
 * @param ctx Active API context.
 * @param parent Model node.
 * @return Non-zero if node represents a part.
 */
PRC_EXPORT uint8_t prc_api_model_item_is_part(prc_context *ctx, prc_api_product *parent);

/**
 * @brief Return number of markups attached to a model item.
 *
 * @param ctx Active API context.
 * @param api_product Product/model node.
 * @return Number of markups attached to the node.
 */
PRC_EXPORT uint32_t prc_api_model_item_number_of_markups(prc_context *ctx, prc_api_product *api_product);

/**
 * @brief Initialize one tessellation entry and optional extra-line companion.
 *
 * @param ctx Active API context.
 * @param data_in Data handle from prc_api_open_contents.
 * @param model_tree Model tree created by prc_api_create_model_tree.
 * @param tess_index Tessellation index in prepared model data.
 * @param api_tess Output tessellation object.
 * @param api_tess_line Optional output for extra line tessellation.
 * @param has_line Output flag indicating whether extra line tessellation exists.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_initialize_tessellation(prc_context* ctx, prc_api_data data_in, prc_api_product *model_tree, uint32_t tess_index, prc_api_tess *api_tess, prc_api_tess *api_tess_line, uint8_t *has_line);

/**
 * @brief How finely geometry that is stored as exact geometry (not as a
 *        tessellation) is tessellated.
 *
 * The level changes only the tessellation that nanoPRC makes from exact
 * geometry. A tessellation that is stored in the file is read as it is, at
 * every level.
 *
 * The names say speed and size, not purpose: they are not "view" and "export".
 */
typedef enum
{
    /** The default: the quickest and the lightest. Curves are sampled more
        coarsely, surfaces are refined to a tolerance that is a fraction of the
        size of the face (and not below a fraction of the size of the body),
        and a trimmed face is drawn with a coarse grid, its trim edge cut
        exactly and joined to the loops it shares with its neighbours. */
    PRC_API_QUALITY_FAST = 0,
    /** In between: the same method as PRC_API_QUALITY_FAST with finer
        tolerances and more samples, about twice FAST's triangles. */
    PRC_API_QUALITY_MEDIUM = 1,
    /** The finest: the slowest, and the most triangles. */
    PRC_API_QUALITY_EXACT = 2
} prc_api_quality;

/**
 * @brief Set how finely exact geometry is tessellated for this context.
 *
 * Call it before prc_api_get_number_tessellations: that call does the
 * approximation, so a level set afterwards would change nothing, and this
 * function then returns PRC_API_ERROR_UNSUPPORTED instead of pretending to.
 * It may be called before prc_api_open_contents; it needs only the context.
 * The default is PRC_API_QUALITY_FAST.
 *
 * @param ctx Active API context.
 * @param quality One of the prc_api_quality levels.
 * @return 0 on success, PRC_API_ERROR_PARAMETER for a ctx that is NULL or a
 *         level that is not one of the three, PRC_API_ERROR_UNSUPPORTED if
 *         the exact geometry of this context has already been approximated.
 */
PRC_EXPORT int prc_api_set_exact_geom_quality(prc_context *ctx, prc_api_quality quality);

/**
 * @brief The level set for this context (PRC_API_QUALITY_FAST if none was).
 */
PRC_EXPORT prc_api_quality prc_api_get_exact_geom_quality(const prc_context *ctx);

/**
 * @brief Read a level from its name: "fast", "medium" or "exact", in any case.
 *
 * It is here, and not in each tool, so that a command line means the same in
 * every program.
 *
 * @return 0 on success, PRC_API_ERROR_PARAMETER if name or quality is NULL or
 *         the name is not one of the three.
 */
PRC_EXPORT int prc_api_quality_from_string(const char *name, prc_api_quality *quality);

/**
 * @brief Get counts of tessellations and extra line tessellations.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param modeltree Model tree root.
 * @param num_tess Output count of tessellations.
 * @param num_line_tess Output count of line tessellations.
 * @param num_exact_geom_tess Output count of exact geometry tessellations.
 * @param exact_geom_only If non-zero, ignore all stored tessellation data and
 *        build every RI's tessellation from its exact geometry instead, even
 *        for RIs that have stored tessellation data. Useful for debugging the
 *        exact geometry tessellation path in isolation. A part whose
 *        tessellation is stored but whose exact geometry has no faces (a
 *        body that is empty, or a part with no body) is left out, since
 *        there is nothing to build it from.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_get_number_tessellations(prc_context *ctx, prc_api_data data, prc_api_product *modeltree, uint32_t *num_tess, uint32_t *num_line_tess, uint32_t *num_exact_geom_tess, uint8_t exact_geom_only);

/**
 * @brief Return number of faces for a tessellation.
 *
 * For a PRC_API_TESS_3D_Compressed tessellation this is still the file's
 * face count, but every face_index gives the whole mesh: the compressed
 * format does not keep each face's triangles apart, so the face only selects
 * a style. Walk face 0 alone to collect the mesh once; walking every face
 * repeats it once per face.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param tess_index Tessellation index.
 * @return Number of faces for the tessellation.
 */
PRC_EXPORT uint32_t prc_api_get_number_faces(prc_context *ctx, prc_api_data data, uint32_t tess_index);

/**
 * @brief Return number of exact geometry objects that have been created.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @return Number of exact geometry objects.
 */
PRC_EXPORT uint32_t prc_api_get_number_exact_geom_objects(prc_context *ctx, prc_api_data data);

/**
 * @brief Return number of shells in an exact geometry object.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param exact_geom_index Exact geometry object index.
 * @return Number of shells in the exact geometry object.
 */
PRC_EXPORT uint32_t prc_api_get_number_exact_geom_shells(prc_context *ctx, prc_api_data data, uint32_t exact_geom_index);

/**
 * @brief Return number of faces in a shell in an exact geometry object.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param exact_geom_index Exact geometry object index.
 * @param shell_index Shell index in the exact geometry object.
 * @return Number of faces in the shell.
 */
PRC_EXPORT uint32_t prc_api_get_number_exact_geom_faces(prc_context *ctx, prc_api_data data, uint32_t exact_geom_index, uint32_t shell_index);

/**
 * @brief Build face wire primitive data for one tessellation face.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param tess_index Tessellation index.
 * @param face_index Face index in tessellation.
 * @param face_out Output face metadata.
 * @param tess_line Output line tessellation data.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_get_line_tessellation_vertices(prc_context *ctx, prc_api_data data, uint32_t tess_index, uint32_t face_index, prc_api_face *face_out, prc_api_tess *tess_line);

/**
 * @brief Build tessellation vertices/primitives for one tessellation face.
 *
 * For a PRC_API_TESS_3D_Compressed tessellation, every face_index gives
 * the whole mesh: the compressed format does not keep each face's triangles
 * apart, so the face only selects a style. Walk face 0 alone to collect the
 * mesh once; walking every face repeats it once per face.
 *
 * @param ctx Active API context.
 * @param data_in Data handle.
 * @param tess_index Tessellation index.
 * @param face_index Face index in tessellation.
 * @param face_out Output face metadata.
 * @param api_tess Output tessellation data.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_get_tessellation_vertices(prc_context *ctx, prc_api_data data_in, uint32_t tess_index, uint32_t face_index, prc_api_face *face_out, prc_api_tess *api_tess);

/**
 * @brief Build tessellation vertices/primitives for exact geometry.
 *
 * @param ctx Active API context.
 * @param data_in Data handle.
 * @param api_tree Model tree root.
 * @param geom_object_index Exact geometry object index.
 * @param shell_index Shell index in the exact geometry object.
 * @param face_index Face index in the shell.
 * @param tess_index Tessellation index in the face.
 * @param api_tess Output tessellation data.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_get_exact_geometry_tessellation_vertices(prc_context *ctx, prc_api_data data_in, prc_api_product *api_tree, uint32_t geom_object_index, uint32_t shell_index, uint32_t face_index, uint32_t tess_index, prc_api_tess *api_tess);

/**
 * @brief Release allocations owned by one exact-geometry API tessellation.
 *
 * Unlike the caller-managed tessellation arrays released through
 * prc_api_release_data, exact-geometry tessellations may allocate their own
 * internal face array and related buffers when materialized through
 * prc_api_get_exact_geometry_tessellation_vertices.
 *
 * @param ctx Active API context.
 * @param tess Exact-geometry tessellation object to release.
 */
PRC_EXPORT void prc_api_release_exact_geometry_tessellation(prc_context *ctx, prc_api_tess *tess);

/**
 * @brief Get one graphics primitive descriptor by index.
 *
 * For a PRC_API_TESS_3D_Compressed tessellation, every face_index gives
 * the whole mesh: the compressed format does not keep each face's triangles
 * apart, so the face only selects a style. Walk face 0 alone to collect the
 * mesh once; walking every face repeats it once per face.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param tess Tessellation object.
 * @param face_index Face index.
 * @param graphics_primitive_index Primitive index for the face.
 * @param graphics_primitive Output primitive descriptor.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_get_graphics_primitive(prc_context *ctx, prc_api_data data, const prc_api_tess *tess, uint32_t face_index, size_t graphics_primitive_index, prc_api_graphic_primitive *graphics_primitive);

/**
 * @brief Return number of graphics primitives for a tessellation object.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param tess Tessellation object.
 * @return Number of graphics primitives available.
 */
PRC_EXPORT size_t prc_api_get_num_graphics_primitives(prc_context *ctx, prc_api_data data, const prc_api_tess *tess);

/**
 * @brief Return whether a face uses material properties.
 *
 * @param ctx Active API context.
 * @param api_tess Tessellation object.
 * @param face_index Face index.
 * @return Non-zero when material data is present.
 */
PRC_EXPORT int prc_api_face_is_material(prc_context *ctx, const prc_api_tess *api_tess, uint32_t face_index);

/**
 * @brief Return whether a face should be skipped for rendering.
 *
 * @param ctx Active API context.
 * @param api_tess Tessellation object.
 * @param face_index Face index.
 * @return Non-zero when face should be skipped.
 */
PRC_EXPORT uint8_t prc_api_skip_face(prc_context *ctx, const prc_api_tess *api_tess, uint32_t face_index);

/**
 * @brief Get material values for a tessellation face.
 *
 * @param ctx Active API context.
 * @param api_tess Tessellation object.
 * @param material Output material payload.
 * @param face_index Face index.
 */
PRC_EXPORT void prc_api_get_face_material(prc_context *ctx, const prc_api_tess *api_tess, prc_api_material *material, uint32_t face_index);

/**
 * @brief Get one of the layers that follow a texture.
 *
 * The format chains textures: a face's texture can be followed by further
 * layers, such as an opacity mask or a reflection, which a renderer combines
 * in order. texture->num_layers says how many follow. layer_out is filled
 * the way a face's texture is, and its own num_layers counts the layers
 * after it. Its image stays valid for as long as the face's texture does.
 *
 * @param ctx Active API context.
 * @param texture A face's texture, or a layer fetched with this function.
 * @param layer 0 for the first layer after texture.
 * @param layer_out Output layer.
 * @return 0 on success, or PRC_API_ERROR_PARAMETER for a NULL pointer or a
 *         layer that does not exist.
 */
PRC_EXPORT int prc_api_get_texture_layer(prc_context *ctx, const prc_api_texture *texture, uint32_t layer, prc_api_texture *layer_out);

/**
 * @brief Get one text primitive from a tessellation.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param tess Tessellation object.
 * @param text_index Text primitive index.
 * @param text_primitive Output text primitive.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_get_text_primitive(prc_context *ctx, prc_api_data data, const prc_api_tess *tess, uint32_t text_index, prc_api_text_primitive *text_primitive);

/** The block line_index'th line primitive of a markup tessellation was stored in: see prc_api_markup_block.
    Returns 0, or an error if tess is not a markup tessellation or line_index is not below num_line_primitives. */
PRC_EXPORT int prc_api_get_markup_line_block(prc_context *ctx, prc_api_data data, const prc_api_tess *tess, uint32_t line_index, prc_api_markup_block *block);

/**
 * @brief Return number of materials represented by a tessellation.
 *
 * @param ctx Active API context.
 * @param data_in Data handle.
 * @param tess Tessellation object.
 * @return Number of materials represented.
 */
PRC_EXPORT uint32_t prc_api_number_of_materials(prc_context *ctx, prc_api_data data_in, const prc_api_tess *tess);

/**
 * @brief Return whether per-vertex material/style payload is present on a face.
 *
 * @param ctx Active API context.
 * @param api_tess Tessellation object.
 * @param face_index Face index.
 * @return Non-zero when vertices carry style/material data.
 */
PRC_EXPORT uint8_t prc_api_vertices_have_material(prc_context *ctx, const prc_api_tess *api_tess, uint32_t face_index);

/**
 * @brief Get expanded face vertices for a tessellation face.
 *
 * For a PRC_API_TESS_3D_Compressed tessellation, every face_index gives
 * the whole mesh: the compressed format does not keep each face's triangles
 * apart, so the face only selects a style. Walk face 0 alone to collect the
 * mesh once; walking every face repeats it once per face.
 *
 * @param ctx Active API context.
 * @param tess Tessellation object.
 * @param face_index Face index.
 * @param vertex_count Output number of expanded vertices.
 * @param vertices Output allocated vertex array.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_get_face_vertices(prc_context *ctx, const prc_api_tess *tess, uint32_t face_index, uint32_t *vertex_count, prc_api_vertex **vertices);

/**
 * @brief Precompute counts needed to allocate model tree arrays.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param num_parts Output part count.
 * @param num_products Output product count.
 * @param num_markups Output markup count.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_prep_model_tree(prc_context *ctx, prc_api_data data, uint32_t *num_parts, uint32_t *num_products, uint32_t *num_markups);

/**
 * @brief Build the API model tree from parsed data.
 *
 * @param ctx Active API context.
 * @param data Data handle.
 * @param parent Output root pointer for the created model tree.
 * @param num_parts Preallocated part capacity from prc_api_prep_model_tree.
 * @param num_products Preallocated product capacity from prc_api_prep_model_tree.
 * @param num_markups Preallocated markup capacity from prc_api_prep_model_tree.
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_create_model_tree(prc_context *ctx, prc_api_data data, prc_api_product **parent, uint32_t num_parts, uint32_t num_products, uint32_t num_markups);

/**
 * @brief Decode a PDF /3DNode /N string into its primary PRC node path and
 *        optional parent product path (present for markups).
 *
 * @param ctx             Active API context.
 * @param pdf_n_str       Full "/N" string from prc_api_node_array::name
 *                        (e.g. "7261101_BODY.8173325f..." or raw hex).
 * @param out_node_path   Receives the target entity's decoded path.
 * @param out_parent_path Optional; receives the parent product's path for
 *                        markups (valid == 0 for products and parts).
 * @return 0 on success, negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_decode_pdf_node_path(prc_context *ctx, const char *pdf_n_str, prc_pdf_node_path *out_node_path, prc_pdf_node_path *out_parent_path);

/**
 * @brief Compare two decoded PRC PDF node paths for exact equality.
 *
 * @return 1 if both paths are valid and identical, 0 otherwise.
 */
PRC_EXPORT int prc_api_pdf_node_path_equals(const prc_pdf_node_path *a, const prc_pdf_node_path *b);

/* PDF /3DNode /N identifiers take the form "<Name>.<HexID>" (or "<HexID>" if
   unnamed). The hex payload is 1 or 2 byte-aligned ISO 14739-1 MSB-first
   bitstreams of WriteUnsignedInteger values:
     - Block 1: FileStructure unique_id0..3 followed by (PRC_TYPE_*, unique_id)
       pairs identifying the target entity, zero-padded to a byte boundary.
     - Block 2 (leaf RepresentationItems & Markups): FileStructure unique_id0..3
       followed by (PRC_TYPE_ASM_ProductOccurrence, unique_id) pairs for the
       owning occurrence path (omitting top-level roots, PartDefinitions, and
       intermediate RI_Sets). */

/**
 * @brief Resolve a PDF 3DView node-array name (/N) to the corresponding
 *        product, representation item, or markup in `model_tree`.
 *
 * @param ctx        Active API context.
 * @param model_tree Root returned by prc_api_create_model_tree.
 * @param pdf_n_str  The prc_api_node_array::name string to resolve.
 * @param out_match  Receives the matched node pointer(s); kind is set to
 *                   PRC_API_PDF_MATCH_NONE if no node matches.
 * @return 0 on success (including no match), negative PRC_API_ERROR_* on
 *         invalid parameters or malformed hex.
 */
PRC_EXPORT int prc_api_find_node_by_pdf_name(prc_context *ctx,
    prc_api_product *model_tree,
    const char *pdf_n_str,
    prc_api_pdf_node_match *out_match);

/**
 * @brief High-level scene walker that builds the model tree, materializes all
 *        stored and exact-BRep tessellations, resolves world transforms and
 *        visibility inheritance, computes world-space bounding boxes, and
 *        invokes @p callback for every matching item.
 *
 * All temporary model-tree and tessellation buffers are released automatically
 * before this function returns.
 * 
 * Like prc_api_create_model_tree, this consumes the parsed tessellation buffers
 * in data; call prc_api_release_data(ctx, data, NULL, 0, NULL, 0, NULL, 0, NULL)
 * afterwards to release data itself
 *
 * @param ctx              Active API context.
 * @param data             Data handle from prc_api_open_contents or prc_api_open_buffer.
 * @param options          Optional traversal flags; pass NULL for defaults.
 * @param callback         Visitor callback invoked per instance (must not be NULL).
 * @param user_data        Opaque pointer forwarded to @p callback.
 * @param scene_bbox_min   Optional; receives minimum world corner of all visible items.
 * @param scene_bbox_max   Optional; receives maximum world corner of all visible items.
 * @param has_scene_bounds Optional; receives 1 if at least one visible item had bounds.
 * @return 0 on completion, a positive value if @p callback stopped early, or a
 * negative PRC_API_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_walk_scene(
    prc_context *ctx,
    prc_api_data data,
    const prc_api_walk_options *options,
    prc_api_scene_visit_fn callback,
    void *user_data,
    double scene_bbox_min[3],
    double scene_bbox_max[3],
    uint8_t *has_scene_bounds);

/* ------------------------------------------------------------------ */
/* Write facility: public types.                                       */
/*                                                                      */
/* Appearance: a representation item can carry its own material and     */
/* textures (prc_api_write_rep_item: has_material, has_material_slots,  */
/* texture_image, texture_layers), and a tessellation per-vertex        */
/* colours (prc_api_write_tessellation: vertex_colors). The writer      */
/* builds the file's colour, material, picture and style tables from    */
/* them. An item given no material gets one shared default material,   */
/* since a file with no style at all stops some viewers drawing.        */
/* ------------------------------------------------------------------ */

/**
 * @brief Tolerance parameter mode for encoder quantization thresholds.
 */
typedef enum
{
    /** Value is an absolute distance in millimetres, independent of model scale. */
    PRC_WRITE_TOL_ABSOLUTE = 0,
    /** Value is a dimensionless fraction of the model bounding-box diagonal. */
    PRC_WRITE_TOL_RELATIVE = 1
} prc_write_tol_mode_t;

/**
 * @brief Encoder tolerance: controls the quantization grid size, and the weld
 * distance of prc_api_mesh_weld_and_split. COMPRESSED merges only vertices at
 * exactly the same position, so a triangle thinner than the tolerance is kept.
 *
 * Construct via the inline helpers below rather than direct struct init.
 */
typedef struct prc_write_tolerance_s
{
    prc_write_tol_mode_t mode;
    double               value; /* mm when ABSOLUTE; fraction when RELATIVE */
} prc_write_tolerance;

/** Construct an absolute tolerance of @p mm millimetres. */
static PRC_INLINE prc_write_tolerance prc_write_tol_absolute(double mm)
{
    prc_write_tolerance t;
    t.mode  = PRC_WRITE_TOL_ABSOLUTE;
    t.value = mm;
    return t;
}

/** Construct a relative tolerance of @p fraction x bbox_diagonal. */
static PRC_INLINE prc_write_tolerance prc_write_tol_relative(double fraction)
{
    prc_write_tolerance t;
    t.mode  = PRC_WRITE_TOL_RELATIVE;
    t.value = fraction;
    return t;
}

/**
 * @brief Resolve a prc_write_tolerance to a concrete millimetre scalar.
 *
 * @param ctx           Active context (receives an error-stack entry if a
 *                      RELATIVE tolerance is paired with a non-positive
 *                      bounding-box diagonal).
 * @param tol           Caller-supplied tolerance specification.
 * @param bbox_diagonal Bounding-box diagonal of the geometry being encoded (mm).
 * @return Resolved tolerance in mm, raised if need be to a floor of
 *         @p bbox_diagonal x 2^-28, which keeps the compressed encoder's
 *         int32 deltas in range. The floor depends only on the model's size,
 *         so a small model (one measured in metres, say) gets the tolerance
 *         it asks for.
 */
PRC_EXPORT double prc_write_tol_resolve(prc_context *ctx, prc_write_tolerance tol, double bbox_diagonal);

/**
 * @brief Checks whether a mesh has any vertex touched by multiple
 * disconnected triangle "fans" (real but uncommon: usually a T-junction or
 * duplicated-vertex artifact from the mesh's source tool, not a modeling
 * error).
 *
 * PRC_API_WRITE_TESS_KIND_COMPRESSED handles such vertices itself, so this
 * is a diagnostic, not a precondition: a mesh for which it returns 1 can
 * still be written compressed. (Earlier versions advised writing such a
 * mesh as PRC_API_WRITE_TESS_KIND_TRIANGLES instead, because Adobe Acrobat
 * had shown an empty model tree for some of them. That was not the
 * vertices: the writer then ended its tessellation section without the
 * closing user_data, and a section ending exactly on a byte boundary
 * gives an empty model tree whatever it contains.) Merges vertices as
 * COMPRESSED itself does (only those at exactly the same position), so the
 * check reflects what COMPRESSED would actually encode.
 *
 * @param ctx           Active context.
 * @param positions     3 doubles per vertex.
 * @param num_positions Number of vertices in @p positions.
 * @param tri_indices   3 vertex indices per triangle (into @p positions).
 * @param num_triangles Number of triangles in @p tri_indices.
 * @param tolerance     Same tolerance the caller intends to pass to
 *                      PRC_API_WRITE_TESS_KIND_COMPRESSED for this mesh.
 * @return 1 if such a vertex exists, 0 if not, negative PRC_ERROR_* on failure.
 */
PRC_EXPORT int prc_api_mesh_has_nonmanifold_fans(prc_context *ctx,
    const double *positions, uint32_t num_positions,
    const uint32_t *tri_indices, uint32_t num_triangles,
    prc_write_tolerance tolerance);

/**
 * @brief Welds coincident vertices (those in the same @p tolerance-sized
 * cell; PRC_API_WRITE_TESS_KIND_COMPRESSED itself merges only vertices at
 * exactly the same position) and additionally
 * splits any vertex touched by multiple disconnected triangle "fans" --
 * see prc_api_mesh_has_nonmanifold_fans's own doc comment for what that
 * means and why it matters -- into one copy per fan, instead of leaving it
 * shared.
 *
 * WHY THIS EXISTS: `prc_api_mesh_has_nonmanifold_fans` only ANSWERS whether
 * a mesh has this defect; a caller writing such a mesh as
 * PRC_API_WRITE_TESS_KIND_TRIANGLES (which, unlike COMPRESSED, does no
 * repair of its own) may want the defect actually fixed. A blunt fix -- fully expanding every triangle corner
 * into its own private vertex, discarding ALL index sharing -- also works,
 * but at a real cost: on ordinary real-world meshes this both roughly
 * triples output size AND silently degrades a reader's normal
 * reconstruction to flat/faceted shading EVERYWHERE, not just at the
 * actual defect site, since a reader can only smooth-average normals
 * across triangles that visibly share a vertex index. This function fixes
 * only the specific vertices that are actually non-manifold: a mesh with,
 * say, one such vertex gets exactly one extra position, not one extra
 * position per triangle. Every other vertex keeps its sharing, so smooth
 * shading is preserved everywhere except the genuinely-discontinuous split
 * points -- where flat/faceted shading is the geometrically CORRECT result
 * anyway, since the fans meeting there are topologically unrelated surface
 * patches that only happen to touch at a single point.
 *
 * WHAT THIS DELIBERATELY DOES NOT DO: PRC_API_WRITE_TESS_KIND_COMPRESSED's
 * own internal preprocessing also resolves edges shared by 3+ triangles
 * (a different, more common real-world mesh-quality issue than the
 * disconnected-fan case above), by giving each such triangle its own
 * private copy of that edge's two endpoints. That step exists only because
 * COMPRESSED's own EdgeBreaker-style traversal assumes at most 2 triangles
 * per edge -- a constraint plain uncompressed TRIANGLES output does not
 * share, since it has no such traversal. This function skips that step
 * accordingly, and doing so matters in practice, not just in theory: on
 * one real mechanical assembly used to validate this function, the edge
 * step alone would have added roughly 390,000 extra vertices, against a
 * few hundred from the fan-vertex splitting this function actually
 * performs. If a caller does intend to hand this function's output to
 * PRC_API_WRITE_TESS_KIND_COMPRESSED rather than _TRIANGLES, that encoder
 * still runs its own full preprocessing (edge step included) internally
 * regardless of what buffer it's given, so this is a safe input either
 * way -- just not a complete substitute for COMPRESSED's own preprocessing
 * if that specific edge case also needs handling.
 *
 * Degenerate (zero-area, post-weld) triangles are also removed, same as
 * PRC_API_WRITE_TESS_KIND_COMPRESSED's own preprocessing -- so
 * @p out_num_triangles may be less than @p num_triangles even where no
 * splitting occurs.
 *
 * OWNERSHIP: the returned arrays are freshly allocated and owned by the
 * caller. Free them with prc_api_mesh_weld_and_split_free (not a plain
 * free()/delete[] -- they were allocated through this context's own
 * allocator hooks, which may differ) once no longer needed, whether or not
 * they end up handed to a write call in between.
 *
 * @param ctx              Active context.
 * @param positions        3 doubles per input vertex.
 * @param num_positions    Number of vertices in @p positions.
 * @param tri_indices      3 vertex indices per triangle (into @p positions).
 * @param num_triangles    Number of triangles in @p tri_indices.
 * @param tolerance        Same tolerance the caller intends to pass to
 *                         PRC_API_WRITE_TESS_KIND_COMPRESSED for this mesh.
 * @param out_positions    Receives a newly allocated array, 3 doubles per
 *                         output vertex.
 * @param out_num_positions Receives the output vertex count.
 * @param out_tri_indices  Receives a newly allocated array, 3 indices per
 *                         output triangle (into *out_positions).
 * @param out_num_triangles Receives the output triangle count.
 * @return 0 on success, negative PRC_ERROR_* on failure (outputs left
 *         untouched).
 */
PRC_EXPORT int prc_api_mesh_weld_and_split(prc_context *ctx,
    const double *positions, uint32_t num_positions,
    const uint32_t *tri_indices, uint32_t num_triangles,
    prc_write_tolerance tolerance,
    double **out_positions, uint32_t *out_num_positions,
    uint32_t **out_tri_indices, uint32_t *out_num_triangles);

/**
 * @brief Frees arrays returned by prc_api_mesh_weld_and_split. Either
 * pointer may be NULL (no-op for that one).
 */
PRC_EXPORT void prc_api_mesh_weld_and_split_free(prc_context *ctx,
    double *positions, uint32_t *tri_indices);

/**
 * @brief Representation-item kind for prc_api_write_rep_item.
 *
 * SURFACE writes a PRC_TYPE_RI_PolyBrepModel representation item (a
 * tessellated *surface* -- triangles, not exact B-Rep geometry, which this
 * write facility does not produce). WIRE writes a PRC_TYPE_RI_PolyWire
 * representation item (line segments / polylines).
 */
typedef enum
{
    PRC_API_WRITE_RI_SURFACE = 0,
    PRC_API_WRITE_RI_WIRE = 1
} prc_api_write_ri_kind_t;

/**
 * @brief One texture layer after an item's main texture.
 *
 * The format chains texture applications: each names the next, and a reader
 * combines them in order. Real files use two kinds after, or instead of, the
 * diffuse image: an opacity mask, a greyscale image whose brightness is how
 * opaque the surface is, and a spherical reflection, an environment image
 * mixed in at a low intensity.
 */
typedef struct prc_api_write_texture_layer_s
{
    /** A prc_api_write_texture_kind value. */
    uint32_t kind;
    /** Raw pixels, or an encoded PNG/JPEG file, per format. */
    const uint8_t *image;
    size_t   image_size;
    /** As texture_format on prc_api_write_rep_item. */
    uint32_t format;
    /** Required for the raw formats; parsed from the file for PNG/JPEG. */
    uint32_t width;
    uint32_t height;
    /** 0 to 1; 0 is read as 1. */
    double   intensity;
} prc_api_write_texture_layer;

/**
 * @brief One representation item attached to a prc_api_write_node.
 *
 * A representation item does not carry geometry itself -- it points at one
 * entry of the tessellation array passed to prc_api_write_prc_file.
 */
typedef struct prc_api_write_rep_item_s
{
    /** SURFACE or WIRE; must match the referenced tessellation entry's kind. */
    prc_api_write_ri_kind_t kind;
    /** 1-based index into the prc_api_write_prc_file `tess_entries` array
        (index 0 of that array is biased_tessellation_index == 1). A value
        of 0 is invalid -- every representation item must reference a real
        tessellation entry. */
    uint32_t biased_tessellation_index;
    /** SURFACE only: 1 if the tessellated surface is a closed (watertight)
        shell, 0 otherwise. Ignored for WIRE. */
    uint8_t  is_closed;

    /** 1 to give this item its own material rather than the writer's shared
        default. Leave 0 and the item is styled exactly as every item written
        before this field existed: one shared terracotta material, which is
        there because a genuinely styleless file stops real viewers rendering
        at all.

        A material written here becomes a GRAPH_Material. By default its
        ambient and diffuse slots point at material_color, its specular slot
        at a dark grey (0.2) and its emissive slot at black;
        has_material_slots below gives each slot its own colour. All four slots are always populated: a material with
        an unset emissive index is rejected outright when a viewer resolves
        it, even though lighter-weight checks upstream accept it. */
    uint8_t  has_material;
    /** Linear RGB in 0..1. The diffuse colour, and also the ambient colour
        unless has_material_slots is 1. */
    double   material_color[3];
    /** Opacity in 0..1; 1 is opaque. A zero here means fully transparent,
        not "unset" -- set it explicitly whenever has_material is 1. */
    double   material_alpha;
    /** Specular exponent in 0..1. Unless has_material_slots is 1, 0 is
        written as 0.3, which with the default grey specular gives a small
        highlight; set has_material_slots to write exactly the value given,
        0 included. */
    double   material_shininess;
    /** 1 to give the ambient, specular and emissive slots the colours below.
        material_color then sets the diffuse slot only, and
        material_shininess is written as given. Leave 0 and ambient takes
        material_color, specular a dark grey (0.2) and emissive black.
        These map onto MTL's Ka, Ks and Ke, with Kd as material_color.

        There is no alpha per slot: a reader takes transparency from the
        item's style, set from material_alpha, and not from the material. */
    uint8_t  has_material_slots;
    /** Linear RGB in 0..1. Read only when has_material_slots is 1. */
    double   material_ambient[3];
    double   material_specular[3];
    double   material_emissive[3];

    /* --- optional diffuse texture ---
       Set has_texture with has_material to map an image across the item.
       By default the image multiplies the material colour rather than
       replacing it, so material_color still matters: leave it at white to see
       the image unaltered, or set texture_function to REPLACE.

       The item's tessellation must supply texture coordinates. Without them
       the reader has no UVs to sample with and the surface renders
       untextured, which is silent rather than an error.

       The image is a diffuse texture unless texture_kind says otherwise,
       and texture_layers can add an opacity mask or a reflection after it.
       Blend functions, alpha testing and generated (projected) coordinates
       all exist in the format and are refused here rather than half-written. */
    /** 1 to attach texture_image below. Requires has_material. */
    uint8_t  has_texture;
    /** Raw pixels, or an encoded PNG/JPEG file, per texture_format. */
    const uint8_t *texture_image;
    /** Bytes at texture_image. For the raw formats only
        texture_width*texture_height*components are read. */
    size_t   texture_image_size;
    /** 0 = RGB bytes, 1 = RGBA bytes, 2 = PNG file, 3 = JPEG file, matching
        prc_api_write_texture_format. */
    uint32_t texture_format;
    /** Required for the raw formats; parsed from the file for PNG/JPEG. */
    uint32_t texture_width;
    uint32_t texture_height;
    /** How the image combines with the material colour, from
        prc_api_write_texture_function. 0 (MODULATE) multiplies the two, as
        before; REPLACE shows the image unaltered whatever material_color
        is. Other values are refused. */
    uint32_t texture_function;
    /** How the image repeats outside 0..1, along u and along v. A
        prc_api_write_texture_wrap value; 0 is repeat. */
    uint32_t texture_wrap_u;
    uint32_t texture_wrap_v;
    /** Where the image sits on the surface, as an OBJ material's map -s and
        -o options give it: the image is sampled at
        u' = texture_scale[0] * u + texture_offset[0], and at the same with
        index 1 for v. A scale of 0 is read as 1, so an item cleared to zero
        places the image exactly as before, and nothing is written for a
        scale of 1 with an offset of 0. A negative or non-finite scale, or a
        non-finite offset, is refused. */
    double   texture_scale[2];
    double   texture_offset[2];
    /** What the main texture is, a prc_api_write_texture_kind value. 0
        (DIFFUSE) colours the surface, as before. */
    uint32_t texture_kind;
    /** 0 to 1; 0 is read as 1. How strongly the main texture applies. A
        diffuse texture with no layers is written as before and ignores it. */
    double   texture_intensity;
    /** Further layers, applied after the main texture in this order. Each
        uses the item's texture coordinates, wrap modes and placement.
        Requires has_texture. */
    const prc_api_write_texture_layer *texture_layers;
    uint32_t num_texture_layers;
} prc_api_write_rep_item;

/** @brief texture_format values for prc_api_write_rep_item. */
typedef enum
{
    PRC_API_WRITE_TEXTURE_RGB = 0,
    PRC_API_WRITE_TEXTURE_RGBA = 1,
    PRC_API_WRITE_TEXTURE_PNG = 2,
    PRC_API_WRITE_TEXTURE_JPEG = 3
} prc_api_write_texture_format;

/** @brief texture_function values for prc_api_write_rep_item.

    These are not the file's own values: 0 here is modulate, so that a
    zeroed item keeps the behaviour it had before the field existed. The
    writer stores modulate as 1 and replace as 2, as the format defines
    them. */
typedef enum
{
    PRC_API_WRITE_TEXTURE_MODULATE = 0,
    PRC_API_WRITE_TEXTURE_REPLACE = 1
} prc_api_write_texture_function;

/** @brief texture_wrap_u / texture_wrap_v values for prc_api_write_rep_item.

    These API values are not the file's. 0 is repeat here, so that an item
    cleared to zero keeps the behaviour it had before the fields existed; the
    writer stores repeat as 1 and clamp to border as 2.

    The format also defines clamp to edge and mirrored repeat. They are not
    offered: Adobe Acrobat 2026.002.22031 shows clamp to edge as clamp to
    border and mirrored repeat as plain repeat. */
typedef enum
{
    /** The image tiles. */
    PRC_API_WRITE_TEXTURE_WRAP_REPEAT = 0,
    /** Beyond 0..1 the surface shows its own colour. */
    PRC_API_WRITE_TEXTURE_WRAP_CLAMP_TO_BORDER = 1
} prc_api_write_texture_wrap;

/** @brief texture_kind and prc_api_write_texture_layer kind values.

    The three kinds real files use. Each is written as those files write it:
    an opacity mask as the opacity attribute with the alpha component, a
    reflection as the spherical-reflection attribute with the colour
    components, and a diffuse texture that other layers follow as the diffuse
    attribute with the colour components. Adobe Acrobat 2026.002.22031 shows
    all three, on their own and after a diffuse texture. The format's other
    attributes (bump, cubical reflection, refraction, specular, ambient,
    emission) appear in no file of the public collection and are not
    offered. */
typedef enum
{
    /** Colours the surface. */
    PRC_API_WRITE_TEXTURE_KIND_DIFFUSE = 0,
    /** A greyscale image: white is opaque, black fully see-through. */
    PRC_API_WRITE_TEXTURE_KIND_OPACITY = 1,
    /** An environment image, typically a 2:1 panorama, reflected by the
        surface. */
    PRC_API_WRITE_TEXTURE_KIND_SPHERICAL_REFLECTION = 2
} prc_api_write_texture_kind;

/**
 * @brief One polyline or line segment for a WIRE tessellation entry.
 *
 * A line segment is an element with num_vertices == 2 and is_closed == 0.
 * A polyline is an element with num_vertices >= 2. Setting is_closed
 * implies a closing edge back to the first vertex; is_continuous marks
 * that this element shares its first vertex with the previous one (a
 * pure rendering hint -- it does not change how vertices are encoded).
 * Vertex positions are deduplicated (exact float match) across every
 * element of the same tessellation entry automatically.
 */
typedef struct prc_api_write_wire_element_s
{
    const float *positions;     /**< 3 floats per vertex: x, y, z. */
    uint32_t     num_vertices;
    uint8_t      is_closed;
    uint8_t      is_continuous;
    /** 4 floats (RGBA) per vertex, or NULL for no per-vertex color. If any
        element of the tessellation entry supplies colors, every vertex of
        every element gets a color -- elements left NULL are filled with
        opaque white. */
    const float *colors;
} prc_api_write_wire_element;

/**
 * @brief Kind selector for prc_api_write_tessellation.
 */
typedef enum
{
    /** Triangulated surface, PRC_TYPE_TESS_3D (uncompressed): positions
        stored verbatim, no welding/quantization. An independent, non-nanoPRC
        PRC reader used for ground-truth verification reads real, exact-match
        geometry back from files using this kind (confirmed on a
        4096-triangle test mesh). Simpler than COMPRESSED (no welding/
        traversal encoding to reason about) but produces larger files with no
        vertex deduplication -- prefer COMPRESSED below for dense meshes
        where file size/memory matter. */
    PRC_API_WRITE_TESS_KIND_TRIANGLES = 0,
    /** Line/polyline geometry: wire_elements below. */
    PRC_API_WRITE_TESS_KIND_WIRE = 1,
    /** Triangulated surface, PRC_TYPE_TESS_3D_Compressed: merging of
        vertices at exactly the same position, removal of triangles with a
        repeated vertex, quantization to `tolerance`, and an
        EdgeBreaker-style traversal encoding -- smaller files than TRIANGLES
        for the same geometry, and the recommended choice for large/dense
        meshes. Round-trips correctly through nanoPRC's own parser (including
        large-scale stress tests). An earlier version of this comment warned
        of a real, then-unresolved bug where an independent, non-nanoPRC PRC
        reader returned null/empty geometry for every COMPRESSED-written
        file; that was fixed (root cause: a large-mesh shard-corruption bug
        in the encoder) and independently confirmed rendering correctly in
        both Adobe Acrobat and PDF-XChange. Reads the same position/normal/
        index/face-group fields as TRIANGLES, below, plus
        `tolerance`/`crease_angle_degrees`. */
    PRC_API_WRITE_TESS_KIND_COMPRESSED = 2,
    /** Markup geometry, PRC_TYPE_TESS_Markup (spec section 7.8.8): strokes,
        filled triangles and embedded text used for callouts, dimensions and
        similar annotations, attached to a node via prc_api_write_node's
        `markups` (not `rep_items` -- a markup is a distinct entity,
        PRC_TYPE_MKP_Markup, not a representation item). See
        `markup_elements` below. */
    PRC_API_WRITE_TESS_KIND_MARKUP = 3
} prc_api_write_tess_kind_t;

/**
 * @brief Billboard/placement block for a markup element, selecting one of
 * the three block modes PRC_TYPE_TESS_Markup defines (spec 7.8.8.8.7-9).
 * Grouping is automatic: consecutive prc_api_write_markup_element entries
 * that share the same block and the same block_origin are written inside
 * one begin/end block pair; a change of either closes the current block
 * (if any) and opens a new one.
 */
typedef enum
{
    /** No block: STROKE/TRIANGLES vertices are plain 3D world coordinates.
        Not valid for TEXT (see prc_api_write_markup_element::kind) -- text
        has no position field of its own in this format, so it must be
        placed via one of the three blocks below. */
    PRC_API_WRITE_MARKUP_NO_BLOCK = 0,
    /** Geometry billboards to face the camera, pivoting around
        block_origin. STROKE/TRIANGLES vertices are 3D offsets from
        block_origin. */
    PRC_API_WRITE_MARKUP_FACE_VIEW = 1,
    /** Geometry is anchored to the on-screen projection of block_origin and
        drawn in pixels from it: for STROKE, vertex positions are (x, y, 0)
        pixel offsets (x right, y up), not world units. The common choice
        for callout leader lines and labels that must stay a fixed size and
        face the screen regardless of camera distance/orientation. */
    PRC_API_WRITE_MARKUP_FRAME_DRAW = 2,
    /** Geometry stays a fixed apparent size on screen regardless of camera
        distance, but (unlike FRAME_DRAW) keeps its 3D orientation.
        STROKE/TRIANGLES vertices are 3D offsets from block_origin. */
    PRC_API_WRITE_MARKUP_FIXED_SIZE = 3
} prc_api_write_markup_block_t;

/**
 * @brief Markup element kind selector for prc_api_write_markup_element.
 */
typedef enum
{
    /** A polyline (or, with is_closed, a line loop): positions/num_vertices,
        num_vertices >= 2. */
    PRC_API_WRITE_MARKUP_STROKE = 0,
    /** A flat list of filled triangles: positions/num_vertices,
        num_vertices a multiple of 3 and >= 3. Not a fan or strip. */
    PRC_API_WRITE_MARKUP_TRIANGLES = 1,
    /** An embedded text string: text/text_width/text_height. Always needs a
        block (see prc_api_write_markup_block_t); origin is ignored (the
        block's own origin positions the text). */
    PRC_API_WRITE_MARKUP_TEXT = 2
} prc_api_write_markup_element_kind_t;

/**
 * @brief Behavior bits for prc_api_write_tessellation::markup_behavior
 * (Table 150, Markup Tessellation Behavior).
 */
typedef enum
{
    PRC_API_WRITE_MARKUP_BEHAVIOR_HIDDEN = 0x01,
    PRC_API_WRITE_MARKUP_BEHAVIOR_HAS_FRAME = 0x02,
    PRC_API_WRITE_MARKUP_BEHAVIOR_NOT_MODIFIABLE = 0x04,
    PRC_API_WRITE_MARKUP_BEHAVIOR_ZOOMABLE = 0x08,
    PRC_API_WRITE_MARKUP_BEHAVIOR_ON_TOP = 0x10,
    /** The text can be flipped to stay readable on screen. */
    PRC_API_WRITE_MARKUP_BEHAVIOR_FLIPABLE = 0x20
} prc_api_write_markup_behavior_t;

/**
 * @brief One element of a PRC_API_WRITE_TESS_KIND_MARKUP tessellation
 * entry's `markup_elements` array.
 *
 * color and line_width are sticky state, not per-element paint: once set
 * (has_color/has_line_width = 1), a value stays in effect for every
 * following element that leaves the corresponding has_* flag at 0, exactly
 * as the underlying format's Color and Line Width entities work (spec
 * 7.8.8.8.12/.16). Leaving has_color/has_line_width at 0 on every element
 * never emits either entity, which real PRC readers draw as black, width 1.
 */
typedef struct prc_api_write_markup_element_s
{
    prc_api_write_markup_element_kind_t kind;

    /* STROKE / TRIANGLES: */
    /** 3 doubles per vertex. See prc_api_write_markup_block_t for what
        coordinate space these are in (world, pixel-offset, or 3D offset
        from block_origin, depending on `block`). */
    const double *positions;
    uint32_t num_vertices;
    /** STROKE only: 1 for a closed line loop back to the first vertex. */
    uint8_t is_closed;

    /* TEXT: */
    const char *text;
    double text_width;
    double text_height;

    /* Common: */
    uint8_t has_color;
    /** RGB, 0..1. The format stores no alpha for markup colors. */
    float color[3];
    /** STROKE only. */
    uint8_t has_line_width;
    double line_width;

    /** STROKE only: 1 to draw this stroke as dashes, with the Line Stipple entity (extra-data type 12) in the
        form of the entity's own description: one inner code, a line style counted from 1, to start the
        stipple, and none to end it. That is the form Adobe Acrobat draws (Datalogics' mkpstip files,
        10 December 2026); the other form the standard shows, 10 doubles and no inner code, Acrobat reads and
        draws no dashes for. Consecutive strokes with the same stipple share one start and end. Only with
        block == PRC_API_WRITE_MARKUP_NO_BLOCK: the stipple is not written inside a billboard block.
        Adobe Acrobat (26.003.22110) gave every stroke the same dashes when several strokes with different
        stipples shared one markup tessellation, and gave each its own pattern when each stroke had a
        tessellation and a markup of its own. To get different patterns in Acrobat, write one markup per
        stroke. */
    uint8_t has_line_stipple;
    /** With has_line_stipple: the dash and gap lengths, alternately, of the line pattern the stipple names
        (a line pattern and a style naming it are added to the file; patterns with the same lengths share
        one). num_stipple_lengths is at least 2, the lengths are not negative and do not all vanish. Acrobat
        takes only the proportions of the lengths and fits about 29 repeats of the pattern to each segment,
        whatever its length. NULL and 0 write the start with line style 0, which Acrobat draws as a dash and
        a gap of equal length of its own. */
    const double *stipple_lengths;
    uint32_t num_stipple_lengths;

    /** PRC_API_WRITE_MARKUP_NO_BLOCK, or one of the three billboard blocks;
        see prc_api_write_markup_block_t. Required (non-NO_BLOCK) for TEXT. */
    prc_api_write_markup_block_t block;
    /** The block's pivot/anchor point, in the tessellation's own local
        coordinates. Ignored when block == PRC_API_WRITE_MARKUP_NO_BLOCK. */
    double block_origin[3];
} prc_api_write_markup_element;

/**
 * @brief Markup type/subtype values for prc_api_write_markup (Table 129).
 * Purely descriptive -- a reader's model tree may use it to label or icon
 * the markup, but it has no effect on how the tessellation itself draws.
 */
typedef enum
{
    PRC_API_WRITE_MARKUP_TYPE_UNKNOWN = 0,
    PRC_API_WRITE_MARKUP_TYPE_TEXT = 1,
    PRC_API_WRITE_MARKUP_TYPE_DIMENSION = 2,
    PRC_API_WRITE_MARKUP_TYPE_ARROW = 3,
    PRC_API_WRITE_MARKUP_TYPE_BALLOON = 4,
    PRC_API_WRITE_MARKUP_TYPE_CIRCLE_CENTER = 5,
    PRC_API_WRITE_MARKUP_TYPE_COORDINATE = 6,
    PRC_API_WRITE_MARKUP_TYPE_DATUM = 7,
    PRC_API_WRITE_MARKUP_TYPE_FASTENER = 8,
    PRC_API_WRITE_MARKUP_TYPE_GDT = 9,
    PRC_API_WRITE_MARKUP_TYPE_LOCATOR = 10,
    PRC_API_WRITE_MARKUP_TYPE_MEASUREMENT_POINT = 11,
    PRC_API_WRITE_MARKUP_TYPE_ROUGHNESS = 12,
    PRC_API_WRITE_MARKUP_TYPE_WELDING = 13,
    PRC_API_WRITE_MARKUP_TYPE_TABLE = 15,
    PRC_API_WRITE_MARKUP_TYPE_OTHER = 16
} prc_api_write_markup_type_t;

/**
 * @brief One markup attached to a prc_api_write_node via its `markups`
 * array (Table 131, PRC_TYPE_MKP_Markup), written into that node's
 * PRODUCT OCCURRENCE (Table 59), not any part definition it may also own.
 *
 * Unlike a representation item, a markup is not geometry the node "owns"
 * for solid-modeling purposes -- it is an annotation that references a
 * tessellation (which must be a PRC_API_WRITE_TESS_KIND_MARKUP entry) by
 * index, the same way prc_api_write_rep_item does. Real-world PRC
 * producers commonly give the PMI content of a model its own node (e.g.
 * named "3D PMI"), a sibling of the parts it annotates rather than
 * attached to any one of them -- a node with markups needs no rep_items,
 * no has_empty_part, and no part at all.
 */
typedef struct prc_api_write_markup_s
{
    /** 1-based index into the prc_api_write_prc_file `tess_entries` array;
        that entry's kind must be PRC_API_WRITE_TESS_KIND_MARKUP. */
    uint32_t biased_tessellation_index;
    /** Name shown in a reader's model tree, or NULL for unnamed. */
    const char *name;
    prc_api_write_markup_type_t markup_type;
    /** Table 129 has no named subtype values; 0 if not used. */
    uint32_t markup_subtype;
} prc_api_write_markup;

/**
 * @brief One entry of the tessellation array passed to prc_api_write_prc_file.
 *
 * Exactly one field group is read, selected by `kind`. There is no
 * deduplication or quantization on the TRIANGLES path -- positions are
 * stored as supplied; use prc_write_tol_resolve if you want to pre-weld
 * vertices yourself before calling in. COMPRESSED reads the same
 * position/normal/index/face-group fields as TRIANGLES; it merges vertices
 * at exactly the same position and quantizes positions to `tolerance`.
 */

/**
 * @brief One triangle fan or triangle strip.
 *
 * Self-describing: the group carries its own indices and its own length, so
 * no two arrays have to be kept in step and no offset into a shared buffer
 * has to be computed by the caller.
 */
typedef struct prc_api_write_tri_group_s
{
    /** Vertex indices into `positions`; num_vertices entries. */
    const uint32_t *vertex_indices;
    /** Normal indices into `normals`, num_vertices entries, or NULL for the
        one-normal-per-group form. Must be NULL if `normals` is NULL, and is
        ignored when must_calculate_normals is set. */
    const uint32_t *normal_indices;
    /** Texture-coordinate indices into `tex_coords` (in PAIRS, like
        tri_indices' own tex_indices), num_vertices entries. Required when the
        tessellation supplies texture coordinates and NULL otherwise. A
        textured group must also supply normal_indices: the one-normal
        textured forms are not written, matching the same restriction on
        textured triangles. */
    const uint32_t *tex_indices;
    /** Vertices in this group; must be >= 3. A fan or strip of n vertices
        draws n-2 triangles. */
    uint32_t num_vertices;
} prc_api_write_tri_group;

/** @brief The fan and strip groups belonging to one face. */
typedef struct prc_api_write_face_groups_s
{
    /** num_fans entries, or NULL when the face has no fans. */
    const prc_api_write_tri_group *fans;
    uint32_t num_fans;
    /** num_strips entries, or NULL when the face has no strips. */
    const prc_api_write_tri_group *strips;
    uint32_t num_strips;
} prc_api_write_face_groups;

typedef struct prc_api_write_tessellation_s
{
    prc_api_write_tess_kind_t kind;

    /* --- PRC_API_WRITE_TESS_KIND_TRIANGLES / _COMPRESSED --- */
    const double *positions;       /**< 3 doubles per vertex. */
    uint32_t      num_positions;
    /** 3 doubles per normal, or NULL to have the encoder compute a normal
        per face group (see face_tri_counts) instead of using a supplied
        one: TRIANGLES computes one flat normal per face from that face's
        first triangle (unless must_calculate_normals is set, below);
        COMPRESSED reconstructs normals from geometry (PRC_TYPE_TESS_3D_
        Compressed's own "recalculate normals" path). Must be NULL if
        must_calculate_normals is set. */
    const double *normals;
    uint32_t      num_normals;
    /** 3 vertex indices per triangle (into `positions`). */
    const uint32_t *tri_indices;
    /** 3 normal indices per triangle (into `normals`), or NULL if `normals`
        is NULL. */
    const uint32_t *norm_indices;
    uint32_t      num_triangles;
    /** Number of consecutive triangles (from tri_indices/norm_indices, in
        order) belonging to each face group; must sum to num_triangles.
        Each face group gets its own normal (computed or supplied). NULL/0
        is legal for COMPRESSED (whole entry treated as one face); TRIANGLES
        requires at least one face. */
    const uint32_t *face_tri_counts;
    uint32_t      num_faces;
    /** COMPRESSED only: quantization tolerance, the largest distance a
        position may move. Vertices closer than this are not merged, so a
        thin triangle keeps its three corners. A zero-valued tolerance
        (the memset(0) default) resolves to prc_write_tol_relative(1e-6).
        Ignored by TRIANGLES. */
    prc_write_tolerance tolerance;
    /** COMPRESSED: only when `normals` is NULL (recalculated-normals path):
        the dihedral angle, in degrees, above which the decoder treats an
        edge as a hard crease instead of smoothing across it. 0 resolves to
        a default of 30 degrees. Ignored when `normals` is supplied (every
        corner's normal is then taken exactly as given, regardless of
        geometric creasing).
        TRIANGLES: only when must_calculate_normals is set -- written
        verbatim (no default substitution) as the stored crease_angle field,
        which the *reader* applies when recomputing per-vertex normals.
        Ignored otherwise. */
    double crease_angle_degrees;
    /** TRIANGLES only: if non-zero, no normal data is written at all
        (`normals`/`norm_indices` must be NULL) -- the reader recomputes
        per-vertex normals from geometry and crease_angle_degrees at read
        time (PRC_TYPE_TESS_3D's own must_calculate_normals convention, the
        convention real-world producers commonly use for this tessellation
        type; see src/prc_write_tess_3d.h for the exact wire format).
        Ignored for COMPRESSED and WIRE. */
    int must_calculate_normals;
    /** TRIANGLES and COMPRESSED: optional texture coordinates, as
        num_tex_coords (u,v) PAIRS -- 2 doubles each. NULL/0 writes none,
        which is the default and was the only possibility before this field
        existed. Must be NULL for WIRE.

        COMPRESSED textures every face of the entry. Where corners that share
        a vertex carry different UVs (a texture seam), the encoder splits the
        vertex into one per UV, so the seam becomes an open edge in the
        compressed mesh; when normals are recalculated (`normals` NULL), they
        are therefore not smoothed across it. Supply `normals` if that
        matters. */
    const double *tex_coords;
    uint32_t      num_tex_coords;
    /** TRIANGLES and COMPRESSED: 3 texture indices per triangle (into `tex_coords`,
        counted in PAIRS -- index 2 means the third (u,v) pair), parallel to
        tri_indices. Required if and only if `tex_coords` is non-NULL. Every
        face is then written with one texture index per vertex.

        The rest of this note is about TRIANGLES. COMPRESSED takes textures
        with or without `normals`.

        Not legal together with the computed-one-normal-per-face path
        (`normals` NULL and `must_calculate_normals` 0): that combination
        needs PRC_FACETESSDATA_TriangleOneNormalTextured. nanoPRC reads that
        kind, but the writer does not produce it, and output using it has not
        been checked against other readers, so the combination is refused.
        Supply `normals`/`norm_indices`, or set `must_calculate_normals`.

        Two wire-format conventions here are not stated by ISO 14739 and were
        measured against real files before being implemented; both are filed
        as pdf-association/pdf-issues#810. The stored coordinate count is a
        count of DOUBLES, not of (u,v) pairs, matching how positions are
        counted; and texture indices are stored pre-multiplied by 2, where
        position and normal indices are pre-multiplied by 3. Neither is
        visible through this API -- it takes pair counts and pair indices --
        but they are why a file written here will not match a reader that
        assumed the specification's "always a multiple of 3" claim. */
    const uint32_t *tex_indices;

    /* --- TRIANGLES: optional fan and strip primitives ---
       A face may carry triangles, triangle fans and triangle strips at once;
       PRC stores them as separate entity groups within the one face, in that
       fixed order. These arrays describe the fan and strip groups; leave them
       NULL/0 and a face is triangles only, which is what every caller written
       before these fields existed gets.

       Each face's groups are given by one prc_api_write_face_groups entry, so
       face_groups has num_faces entries and every group states its own length
       beside its own indices. Nothing has to be kept in step with anything
       else.

       A fan of n vertices draws n-2 triangles, all sharing vertex 0. A strip
       of n vertices draws n-2 triangles, each sharing the previous two
       vertices. Both need n >= 3.

       Normals follow the same rule as triangles: give a group a
       normal_indices array alongside `normals`, or leave it NULL to get the
       one-normal-per-group form (PRC_FACETESSDATA_TriangleFanOneNormal and
       its strip counterpart), where the group's first vertex carries the only
       normal index and the count word is tagged with the format's
       single-normal marker.

       must_calculate_normals cannot be combined with fans or strips and is
       refused: it is a triangles-only mode, both in this project's reader and
       in practice -- across 307 third-party files, 6,878 entities set it and
       7,587 carry fans or strips, and none does both. Give the groups normal
       indices, or leave them NULL for one normal per group. */
    /** Fan and strip groups of each face; num_faces entries, or NULL for a
        triangles-only mesh. */
    const prc_api_write_face_groups *face_groups;

    /* --- optional RGB(A) vertex colours ---
       TRIANGLES, COMPRESSED and WIRE. COMPRESSED takes exactly one colour per
       triangle corner, 3 per triangle in tri_indices order; corners that
       share a vertex may differ. One colour per *vertex reference* in the entity
       groups, not one per entry of `positions`: a position used by three
       triangles is coloured three times, once for each use. That is how the
       format stores it and how a reader counts it back, since the stored
       array carries no count of its own.

       So the expected length is the total number of vertex references the
       tessellation describes: 3 per triangle, plus each fan's and strip's
       vertex count. For WIRE it is one colour per point, or one per segment
       when `vertex_colors_per_segment` is set -- a run of n points has n-1
       segments, or n when the element closes.

       The wire format delta-encodes these: the first colour in full, then one
       bit per entry saying "same as the previous one" and a full colour only
       when it differs. Supplying a flat array of repeated colours is therefore
       cheap, and no caller needs to do the run-length work itself. */
    /** 3 bytes per colour (r,g,b), or 4 (r,g,b,a) when
        `vertex_colors_have_alpha` is set. NULL writes none. */
    const uint8_t *vertex_colors;
    /** Number of colours, not of bytes. */
    uint32_t       num_vertex_colors;
    /** 1 if `vertex_colors` holds four components per colour rather than
        three. */
    int            vertex_colors_have_alpha;
    /** WIRE only: 1 to colour each segment rather than each point. Ignored
        for TRIANGLES, where the format has no per-segment form. */
    int            vertex_colors_per_segment;

    /* --- PRC_API_WRITE_TESS_KIND_WIRE --- */
    const prc_api_write_wire_element *wire_elements;
    uint32_t      num_wire_elements;

    /* --- PRC_API_WRITE_TESS_KIND_MARKUP --- */
    const prc_api_write_markup_element *markup_elements;
    uint32_t      num_markup_elements;
    /** -> tessellation_label (Table 148): the name of the PRC_TYPE_MKP_Markup
        this tessellation belongs to. NULL writes no label. Independent of
        prc_api_write_markup::name, which labels the markup entity itself --
        real producers were not confirmed to keep the two in sync, so this
        API does not assume they must be. */
    const char   *markup_label;
    /** Table 150 behaviour bits, a bitwise OR of prc_api_write_markup_
        behavior_t values, or 0 for none. */
    uint8_t       markup_behavior;
} prc_api_write_tessellation;

/**
 * @brief One node of the product/part assembly tree passed to
 * prc_api_write_prc_file.
 *
 * A node with rep_items attached owns a part definition (with the given
 * bounding box); every node -- with or without a part -- becomes one
 * product occurrence in the output file. Nest sub-assemblies via
 * `children`. Pass a single node with num_children == 0 for the common
 * case of one flat part.
 */
typedef struct prc_api_write_node_s
{
    const prc_api_write_rep_item *rep_items;
    uint32_t num_rep_items;
    /** Axis-aligned bounding box of this node's geometry, in the same
        units as its tessellation entries' positions.

        Written into the PartDefinition entity even when num_rep_items == 0
        and has_empty_part == 1, so set it to something meaningful, such as
        the union of this node's children's boxes. An earlier version of
        this comment said a zero (0,0,0)-(0,0,0) box on such a node blanks
        Adobe Acrobat's model tree. That was a misdiagnosis: the file it came
        from failed because its tree section ended exactly on a byte
        boundary (see prc_write_tree_to_stream), and changing the box only
        moved where the section ended. Zero boxes on empty parts are common
        in files Acrobat displays. */
    double bbox_min[3];
    double bbox_max[3];

    /** 1 to attach a part definition to this node even though
        num_rep_items == 0 (an empty part -- zero representation items,
        but still a real part entity a reader's model tree can show).
        Ignored if num_rep_items > 0, since that already implies a part.
        Real-world PRC producers commonly attach an empty part at every
        intermediate assembly level down to the leaf, not just the leaf
        itself; set this to match that shape. */
    uint8_t has_empty_part;

    /** Markups (annotations: callouts, dimensions, and similar) attached to
        this node's PRODUCT OCCURRENCE, not its part -- a real
        Acrobat-authored file holds its PMI content this way (a dedicated
        product occurrence, often a sibling of the parts it annotates under
        their common parent, not anything attached to a part definition).
        Unlike rep_items, markups never need has_empty_part or a part of
        any kind: this field is independent of num_rep_items/has_empty_part
        and of whichever part (if any) this same node also owns. See
        prc_api_write_markup's own doc comment. */
    const prc_api_write_markup *markups;
    uint32_t num_markups;

    /** Name of this node's product occurrence, as shown in a reader's
        model tree (e.g. Adobe Reader/Acrobat's "Model Tree" panel), or
        NULL for an unnamed occurrence (readers typically fall back to a
        generic label like "node"). */
    const char *name;
    /** Name of this node's part definition -- the entry a reader's model
        tree shows for the underlying geometry/body, distinct from the
        occurrence name above. Only meaningful if num_rep_items > 0; NULL
        for an unnamed part. */
    const char *part_name;

    /** 1 to attach a placement transform to this node (e.g. to position a
        child within its parent's coordinate system), 0 for none. */
    uint8_t has_transform;
    /** Ignored if has_transform == 0. 1 means the identity transform --
        equivalent to omitting a transform, and cheaper on the wire, so
        prefer has_transform = 0 over has_transform = 1 with is_identity =
        1 when you know a node is unplaced. */
    uint8_t is_identity;
    /** Column-major 4x4 placement matrix, used only if has_transform and
        not is_identity. */
    double  transform[16];

    /** Array of `num_children` pointers to child nodes (sub-assemblies).
        NULL/0 for a leaf node. */
    struct prc_api_write_node_s * const *children;
    uint32_t num_children;
} prc_api_write_node;

/**
 * @brief Write a complete, single-file-structure .prc file to `filename`.
 *
 * This is the top-level entry point for the write facility. It encodes
 * every entry of `tess_entries`, walks the product/part tree rooted at
 * `root` (iteratively -- tree depth is caller data, not C call-stack
 * depth), and assembles a full ISO 14739 PRC byte stream (schema/globals,
 * tree, tessellation, geometry, and model-file sections, each
 * zlib-deflated), including a correct main-header section-offset table.
 * The result is a plain .prc file, not yet embedded in a PDF 3D annotation
 * -- pass it to your own PDF tooling (or a future prc_pdf_embed_* entry
 * point, not yet implemented) to get a 3D PDF.
 *
 * @param ctx              Active context.
 * @param filename         Output file path.
 * @param model_name       Name shown for the top-level "model" entry in a
 *                         reader's model tree, or NULL to let the reader
 *                         fall back to its own default label (e.g.
 *                         nanoPRC's own reader assigns unnamed models the
 *                         literal name "model").
 * @param root             Root of the product/part tree to encode. Every
 *                         prc_api_write_rep_item reachable from it must
 *                         reference a valid entry of `tess_entries`.
 * @param tess_entries     Array of tessellations referenced by rep items'
 *                         biased_tessellation_index (1-based: entry 0 of
 *                         this array is index 1).
 * @param num_tess_entries Number of entries in tess_entries.
 * @return 0 on success, negative PRC_ERROR_* code on failure (see
 *         prc_api_print_error_stack for details). Input is checked before
 *         anything is written: a NULL array behind a non-zero count, an
 *         index past the array it indexes, face_tri_counts that do not add
 *         up to num_triangles, a NULL child, or a biased_tessellation_index
 *         outside 1..num_tess_entries is refused with PRC_ERROR_INTERNAL.
 */
PRC_EXPORT int prc_api_write_prc_file(prc_context *ctx, const char *filename,
    const char *model_name, const prc_api_write_node *root,
    const prc_api_write_tessellation *tess_entries, uint32_t num_tess_entries);

/**
 * @brief Same encoding as prc_api_write_prc_file, but returns the complete
 * PRC byte stream in a heap buffer instead of writing it to a file --
 * e.g. to embed it in a PDF via prc_api_pdf_embed_prc without a round trip
 * through disk.
 *
 * @param ctx              Active context.
 * @param model_name       Name shown for the top-level "model" entry in a
 *                         reader's model tree, or NULL to let the reader
 *                         fall back to its own default label -- see
 *                         prc_api_write_prc_file for the full description.
 * @param root             Root of the product/part tree to encode -- see
 *                         prc_api_write_prc_file for the full description.
 * @param tess_entries     Array of tessellations referenced by rep items'
 *                         biased_tessellation_index -- see prc_api_write_
 *                         prc_file for the full description.
 * @param num_tess_entries Number of entries in tess_entries.
 * @param out_buf  Receives a buffer owned by `ctx`'s allocator; release it
 *                 with prc_api_write_prc_buffer_free (or prc_free) when
 *                 done. Set to NULL on failure.
 * @param out_size Receives the buffer's length in bytes.
 * @return 0 on success, negative PRC_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_write_prc_buffer(prc_context *ctx,
    const char *model_name, const prc_api_write_node *root,
    const prc_api_write_tessellation *tess_entries, uint32_t num_tess_entries,
    uint8_t **out_buf, size_t *out_size);

/** @brief Release a buffer returned by prc_api_write_prc_buffer. */
PRC_EXPORT void prc_api_write_prc_buffer_free(prc_context *ctx, uint8_t *buf);

/**
 * @brief Bounding box of the model prc_api_write_prc_file would write, as
 * placed by the tree's transforms.
 *
 * Takes the same tree and tessellation entries as prc_api_write_prc_file
 * and checks them the same way. Each tessellation entry's box is taken from
 * all its positions; every node that draws it moves that box by the
 * transforms from the root down to the node, and the moved corners are
 * added to the result. Under a rotation the result can be a little larger
 * than the true box. The nodes' own bbox_min/bbox_max are not used: they
 * are whatever the caller wrote there, in the node's own coordinates.
 *
 * Pass the result to prc_api_pdf_view_from_bounds for a default view.
 *
 * @param ctx              Active context.
 * @param root             As for prc_api_write_prc_file.
 * @param tess_entries     As for prc_api_write_prc_file.
 * @param num_tess_entries As for prc_api_write_prc_file.
 * @param min_out          Receives the box's lowest corner.
 * @param max_out          Receives the box's highest corner.
 * @param has_bounds       Receives 1, or 0 if the tree draws no positions
 *                         (min_out and max_out are then left unchanged).
 * @return 0 on success, negative PRC_ERROR_* code on input that
 *         prc_api_write_prc_file would refuse.
 */
PRC_EXPORT int prc_api_write_bounds(prc_context *ctx, const prc_api_write_node *root,
    const prc_api_write_tessellation *tess_entries, uint32_t num_tess_entries,
    double min_out[3], double max_out[3], uint8_t *has_bounds);

/**
 * @brief One named camera view for prc_api_pdf_embed_prc, written as a
 * 3DView dictionary referenced from the 3D stream's view array.
 *
 * Camera position is given as an eye/target/up triple (the usual "look-at"
 * form) rather than the PDF format's own camera-to-world matrix + center-
 * of-orbit distance; the conversion is done internally. `eye == target`
 * or `up` parallel to the view direction are degenerate and fall back to
 * an axis-aligned default rather than producing an undefined matrix.
 */
typedef struct prc_pdf_view_spec_s
{
    /** View name, shown in a reader's view list (3DView /XN and /IN), or
        NULL for an unnamed view. */
    const char *name;
    double eye[3];
    double target[3];
    double up[3];
    /** 1 if this is the view a reader should show by default. If no view
        in the array sets this, the first entry is used. */
    uint8_t is_default;
} prc_pdf_view_spec;

/**
 * @brief Options for prc_api_pdf_embed_prc. A NULL options pointer (or any
 * zero-valued field) selects the stated default.
 */
typedef struct prc_pdf_write_options_s
{
    double page_width_pt;   /**< 0 => 792 (11in landscape width, points).
                                  Pass an explicit height greater than the
                                  width for a portrait page instead --
                                  there is no separate orientation flag. */
    double page_height_pt;  /**< 0 => 594 (4:3-aspect landscape height,
                                  points; long edge is the 11in width). */
    double margin_pt;       /**< 0 => 36 (half an inch). */
    /** Named views to embed, or NULL/0 for none. With none, the 3D stream
        gets one view with lighting but no camera, and the framing is left
        to the reader -- which Adobe Acrobat does badly (see
        prc_api_pdf_view_from_bounds). Pass at least a default view. */
    const prc_pdf_view_spec *views;
    uint32_t num_views;
} prc_pdf_write_options;

/**
 * @brief Fill `view` with a default view of a bounding box: named
 * "Default", looking at the box's centre from +x, -y, +z with z up, from
 * about 1.8 box diagonals away, with is_default set.
 *
 * A PDF 3D view with no camera leaves the framing to the reader, and Adobe
 * Acrobat then often shows nothing until the model is fitted by hand, turns
 * the model about a point away from it, and does nothing on Home. This view
 * avoids all three. Get the box from prc_api_write_bounds.
 *
 * @param min  The box's lowest corner.
 * @param max  The box's highest corner.
 * @param view Receives the view. Its name points at a string constant.
 */
PRC_EXPORT void prc_api_pdf_view_from_bounds(const double min[3], const double max[3],
    prc_pdf_view_spec *view);

/**
 * @brief Embed an in-memory PRC byte stream into a new, minimal, single-
 * page PDF 1.7 file as a standard (ISO 32000) 3D annotation -- the same
 * mechanism the PDF files under examples/ in this repository already use,
 * and the one nanoPRC's own PDF reader (prc_api_open_contents on a .pdf
 * path) already round-trips.
 *
 * The page has no static content of its own; the 3D view fills the
 * annotation's rectangle (page size minus margins), with a solid light-
 * blue placeholder appearance shown outside interactive 3D viewers (e.g.
 * printing or thumbnailing) in place of the live 3D content.
 *
 * @param ctx      Active context.
 * @param pdf_path Output file path.
 * @param prc_data Complete PRC byte stream to embed (e.g. from
 *                 prc_api_write_prc_buffer, or read from an existing
 *                 .prc file) -- copied into the output file as-is, with
 *                 no additional PDF-level compression (PRC's own sections
 *                 are already zlib-deflated).
 * @param prc_size Length of prc_data in bytes.
 * @param options  Page/margin/view configuration, or NULL for defaults
 *                 (Letter page, half-inch margins, no named views).
 * @return 0 on success, negative PRC_ERROR_* code on failure.
 */
PRC_EXPORT int prc_api_pdf_embed_prc(prc_context *ctx, const char *pdf_path,
    const uint8_t *prc_data, size_t prc_size, const prc_pdf_write_options *options);

#ifdef __cplusplus
}
#endif

/** @} */

#endif
