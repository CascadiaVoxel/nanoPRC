#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <pybind11/pybind11.h>
#include <pybind11/numpy.h>
#include <pybind11/stl.h>

extern "C" {
#include "prc_api.h"
}

namespace py = pybind11;

namespace {

static std::string safe_string(const char* cstr) {
    return cstr ? std::string(cstr) : std::string();
}

static py::dict pdf_node_path_to_python(const prc_pdf_node_path &path) {
    py::dict d;
    d["valid"] = path.valid != 0;
    if (!path.valid) {
        return d;
    }
    py::list fs_uid;
    for (int i = 0; i < 4; ++i) {
        fs_uid.append(path.fs_uid[i]);
    }
    py::list entity_ids;
    for (uint8_t i = 0; i < path.depth && i < PRC_PDF_MAX_NODE_PATH; ++i) {
        entity_ids.append(path.entity_ids[i]);
    }
    d["fs_uid"] = std::move(fs_uid);
    d["entity_ids"] = std::move(entity_ids);
    d["depth"] = path.depth;
    return d;
}

static prc_api_quality quality_from_string_py(const std::string &name) {
    prc_api_quality q = PRC_API_QUALITY_FAST;
    if (prc_api_quality_from_string(name.c_str(), &q) != 0) {
        throw std::invalid_argument("Invalid quality string (expected 'fast', 'medium', or 'exact')");
    }
    return q;
}

/* A name as a Python str. PRC names are not always UTF-8 (prc-db holds names
   in Latin-1), and converting those strictly raises UnicodeDecodeError, so
   bytes that are not UTF-8 become U+FFFD. */
static py::str lenient_str(const char* cstr) {
    if (!cstr) {
        return py::str("");
    }
    PyObject* s = PyUnicode_DecodeUTF8(cstr, static_cast<Py_ssize_t>(std::strlen(cstr)), "replace");
    if (!s) {
        throw py::error_already_set();
    }
    return py::reinterpret_steal<py::str>(s);
}

static py::object attribute_value_to_python(const prc_api_attribute_entry& entry)
{
    switch (entry.type) {
    case PRC_API_INTEGER_ATTRIBUTE:
        return py::int_(entry.value_integer);
    case PRC_API_DOUBLE_ATTRIBUTE:
        return py::float_(entry.value_double);
    case PRC_API_VALUE_SECS_INTEGER_ATTRIBUTE:
        return py::int_(entry.value_secs_integer);
    case PRC_API_STRING_ATTRIBUTE:
        return py::str(safe_string(entry.value_string));
    case PRC_API_VALUE_TIME_ATTRIBUTE:
        return py::int_(entry.value_time);
    default:
        return py::none();
    }
}

static py::list attributes_to_python(const prc_api_attributes* attrs)
{
    py::list bases;
    if (!attrs || attrs->num_base_attributes == 0 || !attrs->base_attributes) {
        return bases;
    }

    for (uint32_t base_index = 0; base_index < attrs->num_base_attributes; ++base_index) {
        const prc_api_attribute_base& base = attrs->base_attributes[base_index];
        py::dict base_obj;
        base_obj["base_title"] = py::str(safe_string(base.attribute_base_title));

        py::list entries;
        if (base.num_attributes > 0 && base.attributes) {
            for (size_t entry_index = 0; entry_index < base.num_attributes; ++entry_index) {
                const prc_api_attribute_entry& entry = base.attributes[entry_index];
                py::dict entry_obj;
                entry_obj["entry_title"] = py::str(safe_string(entry.entry_title));
                entry_obj["type"] = py::int_(static_cast<int>(entry.type));
                entry_obj["value"] = attribute_value_to_python(entry);
                entries.append(entry_obj);
            }
        }

        base_obj["entries"] = entries;
        bases.append(base_obj);
    }

    return bases;
}

static py::dict texture_to_python(const prc_api_texture &tex, const py::object &owner)
{
    py::dict d;
    d["width"] = tex.width;
    d["height"] = tex.height;
    d["num_channels"] = tex.num_channels;
    d["kind"] = py::int_(static_cast<int>(tex.kind));
    d["mapping_attributes"] = tex.mapping_attributes;
    d["intensity"] = tex.intensity;
    d["components"] = tex.components;
    d["wrap_u"] = tex.wrap_u;
    d["wrap_v"] = tex.wrap_v;
    d["num_layers"] = tex.num_layers;
    d["has_transform"] = tex.has_transform != 0;

    if (tex.has_transform) {
        py::list xform;
        for (int i = 0; i < 9; ++i) xform.append(tex.transform[i]);
        d["transform"] = std::move(xform);
    }
    else {
        d["transform"] = py::none();
    }

    if (tex.data && tex.width > 0 && tex.height > 0 && tex.num_channels > 0) {
        std::vector<py::ssize_t> shape = {
            static_cast<py::ssize_t>(tex.height),
            static_cast<py::ssize_t>(tex.width),
            static_cast<py::ssize_t>(tex.num_channels)
        };
        std::vector<py::ssize_t> strides = {
            static_cast<py::ssize_t>(tex.width * tex.num_channels),
            static_cast<py::ssize_t>(tex.num_channels),
            static_cast<py::ssize_t>(1)
        };
        py::buffer_info info(tex.data, sizeof(unsigned char),
            py::format_descriptor<unsigned char>::format(), 3, shape, strides);
        d["data"] = py::array(info, owner);
    }
    else {
        d["data"] = py::none();
    }
    return d;
}

static prc_write_tolerance parse_write_tolerance(const std::string &mode_str, double value)
{
    std::string m = mode_str;
    for (char &c : m) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (m == "relative") return prc_write_tol_relative(value);
    if (m == "absolute") return prc_write_tol_absolute(value);
    throw std::invalid_argument("tol_mode must be 'relative' or 'absolute'");
}

static py::array make_float_array_from_vertex_field(
    const prc_api_tess_vertex_buffer& buffer,
    const float* field_ptr,
    size_t component_count,
    const py::object& owner)
{
    if (!buffer.vertices || buffer.num_vertices == 0) {
        std::vector<py::ssize_t> shape = {0, static_cast<py::ssize_t>(component_count)};
        std::vector<py::ssize_t> strides = { static_cast<py::ssize_t>(sizeof(prc_api_vertex)), static_cast<py::ssize_t>(sizeof(float)) };
        py::buffer_info info(
            nullptr,
            sizeof(float),
            py::format_descriptor<float>::format(),
            2,
            shape,
            strides
        );
        return py::array(info, owner);
    }

    std::vector<py::ssize_t> shape = { static_cast<py::ssize_t>(buffer.num_vertices), static_cast<py::ssize_t>(component_count) };
    std::vector<py::ssize_t> strides = { static_cast<py::ssize_t>(sizeof(prc_api_vertex)), static_cast<py::ssize_t>(sizeof(float)) };
    py::buffer_info info(
        const_cast<float*>(field_ptr),
        sizeof(float),
        py::format_descriptor<float>::format(),
        2,
        shape,
        strides
    );

    return py::array(info, owner);
}

static py::array make_uint32_array(const uint32_t* data, size_t count, const py::object& owner)
{
    if (!data || count == 0) {
        std::vector<py::ssize_t> shape = {0};
        std::vector<py::ssize_t> strides = { static_cast<py::ssize_t>(sizeof(uint32_t)) };
        py::buffer_info info(
            nullptr,
            sizeof(uint32_t),
            py::format_descriptor<uint32_t>::format(),
            1,
            shape,
            strides
        );
        return py::array(info, owner);
    }

    std::vector<py::ssize_t> shape = { static_cast<py::ssize_t>(count) };
    std::vector<py::ssize_t> strides = { static_cast<py::ssize_t>(sizeof(uint32_t)) };
    py::buffer_info info(
        const_cast<uint32_t*>(data),
        sizeof(uint32_t),
        py::format_descriptor<uint32_t>::format(),
        1,
        shape,
        strides
    );

    return py::array(info, owner);
}

struct OwnedWriteTessellation
{
    prc_api_write_tessellation tess = {};
    std::vector<double> positions;
    std::vector<double> normals;
    std::vector<uint32_t> tri_indices;
    std::vector<uint32_t> norm_indices;
    std::vector<uint32_t> face_tri_counts;
    std::vector<double> tex_coords;
    std::vector<uint32_t> tex_indices;
    std::vector<uint8_t> vertex_colors;
    std::vector<prc_api_write_face_groups> face_groups;
    std::vector<std::vector<prc_api_write_tri_group>> group_structs;
    std::vector<std::vector<uint32_t>> group_indices;
    std::vector<prc_api_write_wire_element> wire_elements;
    std::vector<std::vector<float>> wire_pos_storage;
    std::vector<std::vector<float>> wire_col_storage;
    std::vector<prc_api_write_markup_element> markup_elements;
    std::vector<std::vector<double>> markup_pos_storage;
    std::vector<std::string> markup_text_storage;
    std::string markup_label_storage;
};

struct OwnedWriteNode
{
    prc_api_write_node node = {};
    std::vector<prc_api_write_rep_item> rep_items;
    std::vector<std::string> rep_tex_storage;
    std::vector<std::vector<prc_api_write_texture_layer>> rep_tex_layers;
    std::vector<std::vector<std::string>> rep_tex_layer_storage;
    std::vector<prc_api_write_markup> markups;
    std::vector<std::string> markup_names;
    std::vector<std::unique_ptr<OwnedWriteNode>> children_storage;
    std::vector<prc_api_write_node *> child_ptrs;
    std::string name_storage;
    std::string part_name_storage;
};

static std::string to_lower_ascii(std::string value)
{
    for (char &c : value) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

static prc_api_write_ri_kind_t parse_ri_kind(const py::handle &h)
{
    if (py::isinstance<py::str>(h)) {
        std::string s = to_lower_ascii(py::cast<std::string>(h));
        if (s == "surface")
            return PRC_API_WRITE_RI_SURFACE;
        if (s == "wire")
            return PRC_API_WRITE_RI_WIRE;
    }

    int v = py::cast<int>(h);
    if (v == static_cast<int>(PRC_API_WRITE_RI_SURFACE))
        return PRC_API_WRITE_RI_SURFACE;
    if (v == static_cast<int>(PRC_API_WRITE_RI_WIRE))
        return PRC_API_WRITE_RI_WIRE;
    throw std::runtime_error("invalid rep-item kind");
}

static prc_api_write_tess_kind_t parse_tess_kind(const py::handle &h)
{
    if (py::isinstance<py::str>(h)) {
        std::string s = to_lower_ascii(py::cast<std::string>(h));
        if (s == "triangles") return PRC_API_WRITE_TESS_KIND_TRIANGLES;
        if (s == "wire") return PRC_API_WRITE_TESS_KIND_WIRE;
        if (s == "compressed") return PRC_API_WRITE_TESS_KIND_COMPRESSED;
        if (s == "markup") return PRC_API_WRITE_TESS_KIND_MARKUP;
    }
    int v = py::cast<int>(h);
    if (v >= PRC_API_WRITE_TESS_KIND_TRIANGLES && v <= PRC_API_WRITE_TESS_KIND_MARKUP)
        return static_cast<prc_api_write_tess_kind_t>(v);
    throw std::runtime_error("invalid tessellation kind");
}

static std::vector<double> read_vec3d_array(const py::handle &h, const char *field_name)
{
    py::object obj = py::reinterpret_borrow<py::object>(h);
    py::array_t<double, py::array::c_style | py::array::forcecast> arr(obj);
    py::buffer_info info = arr.request();

    if (info.ndim != 2 || info.shape[1] != 3)
        throw std::runtime_error(std::string(field_name) + " must be shape (N,3)");

    const size_t count = static_cast<size_t>(info.shape[0]) * 3;
    const auto *src = static_cast<const double*>(info.ptr);
    return std::vector<double>(src, src + count);
}

static std::vector<uint32_t> read_u32_index_array(const py::handle &h, const char *field_name)
{
    py::object obj = py::reinterpret_borrow<py::object>(h);
    py::array_t<uint32_t, py::array::c_style | py::array::forcecast> arr(obj);
    py::buffer_info info = arr.request();

    if (info.ndim == 1) {
        const size_t count = static_cast<size_t>(info.shape[0]);
        const auto *src = static_cast<const uint32_t*>(info.ptr);
        return std::vector<uint32_t>(src, src + count);
    }

    if (info.ndim == 2 && info.shape[1] == 3) {
        const size_t count = static_cast<size_t>(info.shape[0]) * 3;
        const auto *src = static_cast<const uint32_t*>(info.ptr);
        return std::vector<uint32_t>(src, src + count);
    }

    throw std::runtime_error(std::string(field_name) + " must be shape (N,3) or flat 1D");
}

static std::vector<uint32_t> read_u32_1d_array(const py::handle &h, const char *field_name)
{
    py::object obj = py::reinterpret_borrow<py::object>(h);
    py::array_t<uint32_t, py::array::c_style | py::array::forcecast> arr(obj);
    py::buffer_info info = arr.request();
    if (info.ndim != 1)
        throw std::runtime_error(std::string(field_name) + " must be 1D");

    const size_t count = static_cast<size_t>(info.shape[0]);
    const auto *src = static_cast<const uint32_t*>(info.ptr);
    return std::vector<uint32_t>(src, src + count);
}

static std::vector<double> read_vec2d_array(const py::handle &h, const char *field_name)
{
    py::object obj = py::reinterpret_borrow<py::object>(h);
    py::array_t<double, py::array::c_style | py::array::forcecast> arr(obj);
    py::buffer_info info = arr.request();
    if (info.ndim != 2 || info.shape[1] != 2)
        throw std::runtime_error(std::string(field_name) + " must be shape (N,2)");
    const size_t count = static_cast<size_t>(info.shape[0]) * 2;
    const auto *src = static_cast<const double *>(info.ptr);
    return std::vector<double>(src, src + count);
}

static std::vector<float> read_f32_array(const py::handle &h, const char *field_name, py::ssize_t expected_cols)
{
    py::object obj = py::reinterpret_borrow<py::object>(h);
    py::array_t<float, py::array::c_style | py::array::forcecast> arr(obj);
    py::buffer_info info = arr.request();
    if (info.ndim != 2 || info.shape[1] != expected_cols)
        throw std::runtime_error(std::string(field_name) + " must have shape (N," + std::to_string(expected_cols) + ")");
    const size_t count = static_cast<size_t>(info.shape[0]) * static_cast<size_t>(expected_cols);
    const auto *src = static_cast<const float *>(info.ptr);
    return std::vector<float>(src, src + count);
}

static std::vector<uint8_t> read_u8_color_array(const py::handle &h, const char *field_name, int &has_alpha)
{
    py::object obj = py::reinterpret_borrow<py::object>(h);
    py::array_t<uint8_t, py::array::c_style | py::array::forcecast> arr(obj);
    py::buffer_info info = arr.request();
    if (info.ndim != 2 || (info.shape[1] != 3 && info.shape[1] != 4))
        throw std::runtime_error(std::string(field_name) + " must have shape (N,3) or (N,4)");
    has_alpha = (info.shape[1] == 4) ? 1 : 0;
    const size_t count = static_cast<size_t>(info.shape[0]) * static_cast<size_t>(info.shape[1]);
    const auto *src = static_cast<const uint8_t *>(info.ptr);
    return std::vector<uint8_t>(src, src + count);
}

static void set_vec3(double dst[3], const py::dict &d, const char *key, const double defaults[3])
{
    if (!d.contains(py::str(key))) {
        dst[0] = defaults[0];
        dst[1] = defaults[1];
        dst[2] = defaults[2];
        return;
    }

    py::sequence seq = py::cast<py::sequence>(d[py::str(key)]);
    if (py::len(seq) != 3)
        throw std::runtime_error(std::string(key) + " must have 3 elements");
    for (int i = 0; i < 3; ++i)
        dst[i] = py::cast<double>(seq[i]);
}

static OwnedWriteTessellation parse_write_tessellation(const py::dict &d)
{
    OwnedWriteTessellation out;
    out.tess.kind = parse_tess_kind(d[py::str("kind")]);

    if (out.tess.kind == PRC_API_WRITE_TESS_KIND_WIRE) {
        py::sequence elems = py::cast<py::sequence>(d[py::str("wire_elements")]);
        size_t n = static_cast<size_t>(py::len(elems));
        out.wire_elements.resize(n);
        out.wire_pos_storage.resize(n);
        out.wire_col_storage.resize(n);
        for (size_t i = 0; i < n; ++i) {
            py::dict ed = py::cast<py::dict>(elems[i]);
            out.wire_pos_storage[i] = read_f32_array(ed[py::str("positions")], "positions", 3);
            out.wire_elements[i].positions = out.wire_pos_storage[i].data();
            out.wire_elements[i].num_vertices = static_cast<uint32_t>(out.wire_pos_storage[i].size() / 3);
            if (ed.contains(py::str("is_closed")))
                out.wire_elements[i].is_closed = py::cast<bool>(ed[py::str("is_closed")]) ? 1 : 0;
            if (ed.contains(py::str("is_continuous")))
                out.wire_elements[i].is_continuous = py::cast<bool>(ed[py::str("is_continuous")]) ? 1 : 0;
            if (ed.contains(py::str("colors")) && !ed[py::str("colors")].is_none()) {
                out.wire_col_storage[i] = read_f32_array(ed[py::str("colors")], "colors", 4);
                out.wire_elements[i].colors = out.wire_col_storage[i].data();
            }
        }
        out.tess.wire_elements = out.wire_elements.empty() ? nullptr : out.wire_elements.data();
        out.tess.num_wire_elements = static_cast<uint32_t>(out.wire_elements.size());
        return out;
    }

    if (out.tess.kind == PRC_API_WRITE_TESS_KIND_MARKUP) {
        if (d.contains(py::str("markup_label")) && !d[py::str("markup_label")].is_none()) {
            out.markup_label_storage = py::cast<std::string>(d[py::str("markup_label")]);
            out.tess.markup_label = out.markup_label_storage.c_str();
        }
        if (d.contains(py::str("markup_behavior")))
            out.tess.markup_behavior = static_cast<uint8_t>(py::cast<uint32_t>(d[py::str("markup_behavior")]));

        py::sequence elems = py::cast<py::sequence>(d[py::str("markup_elements")]);
        size_t n = static_cast<size_t>(py::len(elems));
        out.markup_elements.resize(n);
        out.markup_pos_storage.resize(n);
        out.markup_text_storage.resize(n);
        const double zero3[3] = { 0.0, 0.0, 0.0 };

        for (size_t i = 0; i < n; ++i) {
            py::dict ed = py::cast<py::dict>(elems[i]);
            auto &me = out.markup_elements[i];
            me.kind = static_cast<prc_api_write_markup_element_kind_t>(py::cast<int>(ed[py::str("kind")]));
            if (ed.contains(py::str("positions")) && !ed[py::str("positions")].is_none()) {
                out.markup_pos_storage[i] = read_vec3d_array(ed[py::str("positions")], "positions");
                me.positions = out.markup_pos_storage[i].data();
                me.num_vertices = static_cast<uint32_t>(out.markup_pos_storage[i].size() / 3);
            }
            if (ed.contains(py::str("is_closed")))
                me.is_closed = py::cast<bool>(ed[py::str("is_closed")]) ? 1 : 0;
            if (ed.contains(py::str("text")) && !ed[py::str("text")].is_none()) {
                out.markup_text_storage[i] = py::cast<std::string>(ed[py::str("text")]);
                me.text = out.markup_text_storage[i].c_str();
            }
            if (ed.contains(py::str("text_width"))) me.text_width = py::cast<double>(ed[py::str("text_width")]);
            if (ed.contains(py::str("text_height"))) me.text_height = py::cast<double>(ed[py::str("text_height")]);
            if (ed.contains(py::str("color")) && !ed[py::str("color")].is_none()) {
                py::sequence c = py::cast<py::sequence>(ed[py::str("color")]);
                if (py::len(c) != 3) throw std::runtime_error("markup color must have 3 elements");
                me.has_color = 1;
                for (int k = 0; k < 3; ++k) me.color[k] = py::cast<float>(c[k]);
            }
            if (ed.contains(py::str("line_width")) && !ed[py::str("line_width")].is_none()) {
                me.has_line_width = 1;
                me.line_width = py::cast<double>(ed[py::str("line_width")]);
            }
            if (ed.contains(py::str("block")))
                me.block = static_cast<prc_api_write_markup_block_t>(py::cast<int>(ed[py::str("block")]));
            set_vec3(me.block_origin, ed, "block_origin", zero3);
        }
        out.tess.markup_elements = out.markup_elements.empty() ? nullptr : out.markup_elements.data();
        out.tess.num_markup_elements = static_cast<uint32_t>(out.markup_elements.size());
        return out;
    }

    // Surface tessellations: TRIANGLES or COMPRESSED
    out.positions = read_vec3d_array(d[py::str("positions")], "positions");
    out.tess.positions = out.positions.data();
    out.tess.num_positions = static_cast<uint32_t>(out.positions.size() / 3);

    if (d.contains(py::str("normals")) && !d[py::str("normals")].is_none()) {
        out.normals = read_vec3d_array(d[py::str("normals")], "normals");
        out.tess.normals = out.normals.data();
        out.tess.num_normals = static_cast<uint32_t>(out.normals.size() / 3);
    }

    if (d.contains(py::str("tri_indices")) && !d[py::str("tri_indices")].is_none()) {
        out.tri_indices = read_u32_index_array(d[py::str("tri_indices")], "tri_indices");
        if ((out.tri_indices.size() % 3) != 0)
            throw std::runtime_error("tri_indices length must be divisible by 3");
        out.tess.tri_indices = out.tri_indices.data();
        out.tess.num_triangles = static_cast<uint32_t>(out.tri_indices.size() / 3);
    }

    if (d.contains(py::str("norm_indices")) && !d[py::str("norm_indices")].is_none()) {
        out.norm_indices = read_u32_index_array(d[py::str("norm_indices")], "norm_indices");
        if (out.norm_indices.size() != out.tri_indices.size())
            throw std::runtime_error("norm_indices must match tri_indices element count");
        out.tess.norm_indices = out.norm_indices.data();
    }
    else if (!out.normals.empty() && !out.tri_indices.empty()) {
        out.norm_indices = out.tri_indices;
        out.tess.norm_indices = out.norm_indices.data();
    }

    if (d.contains(py::str("face_tri_counts")) && !d[py::str("face_tri_counts")].is_none()) {
        out.face_tri_counts = read_u32_1d_array(d[py::str("face_tri_counts")], "face_tri_counts");
    }
    else {
        out.face_tri_counts.push_back(out.tess.num_triangles);
    }

    uint64_t face_sum = 0;
    for (uint32_t v : out.face_tri_counts) face_sum += v;
    if (face_sum != out.tess.num_triangles)
        throw std::runtime_error("sum(face_tri_counts) must equal num_triangles");

    out.tess.face_tri_counts = out.face_tri_counts.data();
    out.tess.num_faces = static_cast<uint32_t>(out.face_tri_counts.size());

    if (d.contains(py::str("tex_coords")) && !d[py::str("tex_coords")].is_none()) {
        out.tex_coords = read_vec2d_array(d[py::str("tex_coords")], "tex_coords");
        out.tess.tex_coords = out.tex_coords.data();
        out.tess.num_tex_coords = static_cast<uint32_t>(out.tex_coords.size() / 2);
        out.tex_indices = read_u32_index_array(d[py::str("tex_indices")], "tex_indices");
        out.tess.tex_indices = out.tex_indices.data();
    }

    if (d.contains(py::str("vertex_colors")) && !d[py::str("vertex_colors")].is_none()) {
        int has_alpha = 0;
        out.vertex_colors = read_u8_color_array(d[py::str("vertex_colors")], "vertex_colors", has_alpha);
        out.tess.vertex_colors = out.vertex_colors.data();
        out.tess.vertex_colors_have_alpha = has_alpha;
        out.tess.num_vertex_colors = static_cast<uint32_t>(out.vertex_colors.size() / (has_alpha ? 4 : 3));
    }

    if (d.contains(py::str("face_groups")) && !d[py::str("face_groups")].is_none()) {
        py::sequence fg_seq = py::cast<py::sequence>(d[py::str("face_groups")]);
        if (py::len(fg_seq) != out.tess.num_faces)
            throw std::runtime_error("face_groups length must equal num_faces");
        out.face_groups.resize(out.tess.num_faces);
        out.group_structs.resize(out.tess.num_faces);

        auto parse_tri_groups = [&](const py::sequence &gseq) -> std::pair<prc_api_write_tri_group *, uint32_t> {
            size_t cnt = static_cast<size_t>(py::len(gseq));
            if (cnt == 0) return { nullptr, 0 };
            size_t start_idx = out.group_structs.back().size();
            for (size_t j = 0; j < cnt; ++j) {
                py::dict gd = py::cast<py::dict>(gseq[j]);
                prc_api_write_tri_group tg = {};
                out.group_indices.push_back(read_u32_1d_array(gd[py::str("vertex_indices")], "vertex_indices"));
                tg.vertex_indices = out.group_indices.back().data();
                tg.num_vertices = static_cast<uint32_t>(out.group_indices.back().size());
                if (gd.contains(py::str("normal_indices")) && !gd[py::str("normal_indices")].is_none()) {
                    out.group_indices.push_back(read_u32_1d_array(gd[py::str("normal_indices")], "normal_indices"));
                    tg.normal_indices = out.group_indices.back().data();
                }
                if (gd.contains(py::str("tex_indices")) && !gd[py::str("tex_indices")].is_none()) {
                    out.group_indices.push_back(read_u32_1d_array(gd[py::str("tex_indices")], "tex_indices"));
                    tg.tex_indices = out.group_indices.back().data();
                }
                out.group_structs.back().push_back(tg);
            }
            return { &out.group_structs.back()[start_idx], static_cast<uint32_t>(cnt) };
        };

        for (size_t fi = 0; fi < out.tess.num_faces; ++fi) {
            py::dict fgd = py::cast<py::dict>(fg_seq[fi]);
            size_t total_groups = 0;
            if (fgd.contains(py::str("fans")) && !fgd[py::str("fans")].is_none())
                total_groups += py::len(py::cast<py::sequence>(fgd[py::str("fans")]));
            if (fgd.contains(py::str("strips")) && !fgd[py::str("strips")].is_none())
                total_groups += py::len(py::cast<py::sequence>(fgd[py::str("strips")]));
            out.group_structs[fi].reserve(total_groups);
            // Temporarily swap to back so parse_tri_groups appends to group_structs[fi]
            std::swap(out.group_structs[fi], out.group_structs.back());
            if (fgd.contains(py::str("fans")) && !fgd[py::str("fans")].is_none()) {
                auto p = parse_tri_groups(py::cast<py::sequence>(fgd[py::str("fans")]));
                out.face_groups[fi].fans = p.first;
                out.face_groups[fi].num_fans = p.second;
            }
            if (fgd.contains(py::str("strips")) && !fgd[py::str("strips")].is_none()) {
                auto p = parse_tri_groups(py::cast<py::sequence>(fgd[py::str("strips")]));
                out.face_groups[fi].strips = p.first;
                out.face_groups[fi].num_strips = p.second;
            }
            std::swap(out.group_structs[fi], out.group_structs.back());
        }
        out.tess.face_groups = out.face_groups.data();
    }

    if (d.contains(py::str("tol_value"))) {
        std::string mode = d.contains(py::str("tol_mode")) ? py::cast<std::string>(d[py::str("tol_mode")]) : "relative";
        out.tess.tolerance = parse_write_tolerance(mode, py::cast<double>(d[py::str("tol_value")]));
    }

    if (d.contains(py::str("crease_angle_degrees")))
        out.tess.crease_angle_degrees = py::cast<double>(d[py::str("crease_angle_degrees")]);
    if (d.contains(py::str("must_calculate_normals")))
        out.tess.must_calculate_normals = py::cast<bool>(d[py::str("must_calculate_normals")]) ? 1 : 0;
    return out;
}

static void parse_write_rep_item_appearance(
    const py::dict &rep,
    prc_api_write_rep_item &item,
    std::vector<std::string> &tex_storage,
    std::vector<std::vector<prc_api_write_texture_layer>> &layers_storage,
    std::vector<std::vector<std::string>> &layer_bytes_storage)
{
    const double white[3] = { 1.0, 1.0, 1.0 };
    const double dark_grey[3] = { 0.2, 0.2, 0.2 };
    const double black[3] = { 0.0, 0.0, 0.0 };

    if (rep.contains(py::str("has_material")) && py::cast<bool>(rep[py::str("has_material")])) {
        item.has_material = 1;
        set_vec3(item.material_color, rep, "material_color", white);
        item.material_alpha = rep.contains(py::str("material_alpha"))
            ? py::cast<double>(rep[py::str("material_alpha")]) : 1.0;
        item.material_shininess = rep.contains(py::str("material_shininess"))
            ? py::cast<double>(rep[py::str("material_shininess")]) : 0.0;

        if (rep.contains(py::str("has_material_slots")) && py::cast<bool>(rep[py::str("has_material_slots")])) {
            item.has_material_slots = 1;
            set_vec3(item.material_ambient, rep, "material_ambient", white);
            set_vec3(item.material_specular, rep, "material_specular", dark_grey);
            set_vec3(item.material_emissive, rep, "material_emissive", black);
        }
    }

    if (rep.contains(py::str("has_texture")) && py::cast<bool>(rep[py::str("has_texture")])) {
        item.has_texture = 1;
        py::bytes img_bytes = py::cast<py::bytes>(rep[py::str("texture_image")]);
        tex_storage.push_back(py::cast<std::string>(img_bytes));
        item.texture_image = reinterpret_cast<const uint8_t *>(tex_storage.back().data());
        item.texture_image_size = tex_storage.back().size();

        if (rep.contains(py::str("texture_format")))
            item.texture_format = py::cast<uint32_t>(rep[py::str("texture_format")]);
        if (rep.contains(py::str("texture_width")))
            item.texture_width = py::cast<uint32_t>(rep[py::str("texture_width")]);
        if (rep.contains(py::str("texture_height")))
            item.texture_height = py::cast<uint32_t>(rep[py::str("texture_height")]);
        if (rep.contains(py::str("texture_function")))
            item.texture_function = py::cast<uint32_t>(rep[py::str("texture_function")]);
        if (rep.contains(py::str("texture_wrap_u")))
            item.texture_wrap_u = py::cast<uint32_t>(rep[py::str("texture_wrap_u")]);
        if (rep.contains(py::str("texture_wrap_v")))
            item.texture_wrap_v = py::cast<uint32_t>(rep[py::str("texture_wrap_v")]);
        if (rep.contains(py::str("texture_kind")))
            item.texture_kind = py::cast<uint32_t>(rep[py::str("texture_kind")]);
        if (rep.contains(py::str("texture_intensity")))
            item.texture_intensity = py::cast<double>(rep[py::str("texture_intensity")]);

        if (rep.contains(py::str("texture_scale")) && !rep[py::str("texture_scale")].is_none()) {
            py::sequence s = py::cast<py::sequence>(rep[py::str("texture_scale")]);
            if (py::len(s) != 2) throw std::runtime_error("texture_scale must have 2 elements");
            item.texture_scale[0] = py::cast<double>(s[0]);
            item.texture_scale[1] = py::cast<double>(s[1]);
        }
        if (rep.contains(py::str("texture_offset")) && !rep[py::str("texture_offset")].is_none()) {
            py::sequence o = py::cast<py::sequence>(rep[py::str("texture_offset")]);
            if (py::len(o) != 2) throw std::runtime_error("texture_offset must have 2 elements");
            item.texture_offset[0] = py::cast<double>(o[0]);
            item.texture_offset[1] = py::cast<double>(o[1]);
        }

        if (rep.contains(py::str("texture_layers")) && !rep[py::str("texture_layers")].is_none()) {
            py::sequence layer_seq = py::cast<py::sequence>(rep[py::str("texture_layers")]);
            layers_storage.emplace_back();
            layer_bytes_storage.emplace_back();
            auto &layers = layers_storage.back();
            auto &lbytes = layer_bytes_storage.back();
            layers.reserve(py::len(layer_seq));
            lbytes.reserve(py::len(layer_seq));

            for (py::handle lh : layer_seq) {
                py::dict ld = py::cast<py::dict>(lh);
                prc_api_write_texture_layer layer = {};
                if (ld.contains(py::str("kind")))
                    layer.kind = py::cast<uint32_t>(ld[py::str("kind")]);
                py::bytes lb = py::cast<py::bytes>(ld[py::str("image")]);
                lbytes.push_back(py::cast<std::string>(lb));
                layer.image = reinterpret_cast<const uint8_t *>(lbytes.back().data());
                layer.image_size = lbytes.back().size();
                if (ld.contains(py::str("format")))
                    layer.format = py::cast<uint32_t>(ld[py::str("format")]);
                if (ld.contains(py::str("width")))
                    layer.width = py::cast<uint32_t>(ld[py::str("width")]);
                if (ld.contains(py::str("height")))
                    layer.height = py::cast<uint32_t>(ld[py::str("height")]);
                if (ld.contains(py::str("intensity")))
                    layer.intensity = py::cast<double>(ld[py::str("intensity")]);
                layers.push_back(layer);
            }
            item.texture_layers = layers.empty() ? nullptr : layers.data();
            item.num_texture_layers = static_cast<uint32_t>(layers.size());
        }
    }
}

static std::unique_ptr<OwnedWriteNode> parse_write_node(const py::dict &d)
{
    auto out = std::make_unique<OwnedWriteNode>();

    if (d.contains(py::str("rep_items")) && !d[py::str("rep_items")].is_none()) {
        py::sequence rep_seq = py::cast<py::sequence>(d[py::str("rep_items")]);
        out->rep_items.reserve(static_cast<size_t>(py::len(rep_seq)));

        for (py::handle rep_h : rep_seq) {
            py::dict rep = py::cast<py::dict>(rep_h);
            prc_api_write_rep_item item = {};
            item.kind = parse_ri_kind(rep[py::str("kind")]);
            item.biased_tessellation_index = py::cast<uint32_t>(rep[py::str("biased_tessellation_index")]);
            if (rep.contains(py::str("is_closed")))
                item.is_closed = py::cast<bool>(rep[py::str("is_closed")]) ? 1 : 0;
            parse_write_rep_item_appearance(
                rep, item, out->rep_tex_storage, out->rep_tex_layers, out->rep_tex_layer_storage);
            out->rep_items.push_back(item);
        }
    }

    out->node.rep_items = out->rep_items.empty() ? nullptr : out->rep_items.data();

    if (d.contains(py::str("markups")) && !d[py::str("markups")].is_none()) {
        py::sequence mk_seq = py::cast<py::sequence>(d[py::str("markups")]);
        size_t n = static_cast<size_t>(py::len(mk_seq));
        out->markups.resize(n);
        out->markup_names.resize(n);
        for (size_t i = 0; i < n; ++i) {
            py::dict md = py::cast<py::dict>(mk_seq[i]);
            out->markups[i].biased_tessellation_index = py::cast<uint32_t>(md[py::str("biased_tessellation_index")]);
            if (md.contains(py::str("name")) && !md[py::str("name")].is_none()) {
                out->markup_names[i] = py::cast<std::string>(md[py::str("name")]);
                out->markups[i].name = out->markup_names[i].c_str();
            }
            if (md.contains(py::str("markup_type")))
                out->markups[i].markup_type = static_cast<prc_api_write_markup_type_t>(py::cast<int>(md[py::str("markup_type")]));
            if (md.contains(py::str("markup_subtype")))
                out->markups[i].markup_subtype = py::cast<uint32_t>(md[py::str("markup_subtype")]);
        }
        out->node.markups = out->markups.empty() ? nullptr : out->markups.data();
        out->node.num_markups = static_cast<uint32_t>(out->markups.size());
    }
    out->node.num_rep_items = static_cast<uint32_t>(out->rep_items.size());

    const double bbox_defaults_min[3] = {0.0, 0.0, 0.0};
    const double bbox_defaults_max[3] = {0.0, 0.0, 0.0};
    set_vec3(out->node.bbox_min, d, "bbox_min", bbox_defaults_min);
    set_vec3(out->node.bbox_max, d, "bbox_max", bbox_defaults_max);

    if (d.contains(py::str("has_empty_part")))
        out->node.has_empty_part = py::cast<bool>(d[py::str("has_empty_part")]) ? 1 : 0;

    if (d.contains(py::str("name")) && !d[py::str("name")].is_none()) {
        out->name_storage = py::cast<std::string>(d[py::str("name")]);
        out->node.name = out->name_storage.c_str();
    }

    if (d.contains(py::str("part_name")) && !d[py::str("part_name")].is_none()) {
        out->part_name_storage = py::cast<std::string>(d[py::str("part_name")]);
        out->node.part_name = out->part_name_storage.c_str();
    }

    if (d.contains(py::str("has_transform")))
        out->node.has_transform = py::cast<bool>(d[py::str("has_transform")]) ? 1 : 0;
    if (d.contains(py::str("is_identity")))
        out->node.is_identity = py::cast<bool>(d[py::str("is_identity")]) ? 1 : 0;

    if (d.contains(py::str("transform")) && !d[py::str("transform")].is_none()) {
        py::sequence seq = py::cast<py::sequence>(d[py::str("transform")]);
        if (py::len(seq) != 16)
            throw std::runtime_error("transform must have 16 elements");
        for (int i = 0; i < 16; ++i)
            out->node.transform[i] = py::cast<double>(seq[i]);
    }

    if (d.contains(py::str("children")) && !d[py::str("children")].is_none()) {
        py::sequence child_seq = py::cast<py::sequence>(d[py::str("children")]);
        out->children_storage.reserve(static_cast<size_t>(py::len(child_seq)));
        for (py::handle child_h : child_seq) {
            out->children_storage.push_back(parse_write_node(py::cast<py::dict>(child_h)));
        }
    }

    out->child_ptrs.reserve(out->children_storage.size());
    for (const auto &child : out->children_storage)
        out->child_ptrs.push_back(&child->node);

    out->node.children = out->child_ptrs.empty() ? nullptr : out->child_ptrs.data();
    out->node.num_children = static_cast<uint32_t>(out->child_ptrs.size());

    return out;
}

class Context;

static void context_write_prc_file(
    Context &ctx,
    const std::string &filename,
    const std::string &model_name,
    const py::dict &root,
    const py::sequence &tess_entries);

static py::bytes context_write_prc_buffer(
    Context &ctx,
    const std::string &model_name,
    const py::dict &root,
    const py::sequence &tess_entries);

static void context_pdf_embed_prc(
    Context &ctx,
    const std::string &pdf_path,
    const py::bytes &prc_bytes,
    py::object options_obj);

class Context {
public:
    Context() : ctx_(prc_api_new_context(nullptr)) {
        if (!ctx_) {
            throw std::runtime_error("Failed to create prc_context");
        }
    }

    ~Context() {
        if (ctx_) {
            (void)prc_api_release_context(ctx_);
            ctx_ = nullptr;
        }
    }

    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    Context(Context&& other) noexcept : ctx_(other.ctx_) {
        other.ctx_ = nullptr;
    }

    Context& operator=(Context&& other) noexcept {
        if (this != &other) {
            if (ctx_) {
                (void)prc_api_release_context(ctx_);
            }
            ctx_ = other.ctx_;
            other.ctx_ = nullptr;
        }
        return *this;
    }

    prc_context* raw() const {
        return ctx_;
    }

    void print_error_stack() const {
        prc_api_print_error_stack(ctx_);
    }

    prc_api_quality get_exact_geom_quality() const {
        return prc_api_get_exact_geom_quality(ctx_);
    }

    void set_exact_geom_quality(prc_api_quality quality) {
        int rc = prc_api_set_exact_geom_quality(ctx_, quality);
        if (rc == PRC_API_ERROR_UNSUPPORTED) {
            throw std::runtime_error("Cannot change exact_geom_quality after exact geometry has already been approximated");
        }
        if (rc != 0) {
            throw std::invalid_argument("Invalid exact_geom_quality value");
        }
    }

private:
    prc_context* ctx_;
};

static py::dict decode_pdf_node_path_py(Context &ctx, const std::string &pdf_n_str) {
    prc_pdf_node_path node_path{};
    prc_pdf_node_path parent_path{};
    int rc = prc_api_decode_pdf_node_path(ctx.raw(), pdf_n_str.c_str(), &node_path, &parent_path);
    if (rc != 0) {
        throw std::runtime_error("prc_api_decode_pdf_node_path failed");
    }
    py::dict res;
    res["node_path"] = pdf_node_path_to_python(node_path);
    res["parent_path"] = pdf_node_path_to_python(parent_path);
    return res;
}

static bool context_mesh_has_nonmanifold_fans(
    Context &ctx, const py::handle &positions_h, const py::handle &tri_indices_h,
    const std::string &tol_mode, double tol_value)
{
    std::vector<double> positions = read_vec3d_array(positions_h, "positions");
    std::vector<uint32_t> tri_indices = read_u32_index_array(tri_indices_h, "tri_indices");
    if ((tri_indices.size() % 3) != 0)
        throw std::runtime_error("tri_indices length must be divisible by 3");

    prc_write_tolerance tol = parse_write_tolerance(tol_mode, tol_value);
    int rc = prc_api_mesh_has_nonmanifold_fans(
        ctx.raw(), positions.data(), static_cast<uint32_t>(positions.size() / 3),
        tri_indices.data(), static_cast<uint32_t>(tri_indices.size() / 3), tol);
    if (rc < 0)
        throw std::runtime_error("prc_api_mesh_has_nonmanifold_fans failed");
    return rc != 0;
}

static py::tuple context_mesh_weld_and_split(
    Context &ctx, const py::handle &positions_h, const py::handle &tri_indices_h,
    const std::string &tol_mode, double tol_value)
{
    std::vector<double> positions = read_vec3d_array(positions_h, "positions");
    std::vector<uint32_t> tri_indices = read_u32_index_array(tri_indices_h, "tri_indices");
    if ((tri_indices.size() % 3) != 0)
        throw std::runtime_error("tri_indices length must be divisible by 3");

    prc_write_tolerance tol = parse_write_tolerance(tol_mode, tol_value);
    double *out_positions = nullptr;
    uint32_t out_num_positions = 0;
    uint32_t *out_tri_indices = nullptr;
    uint32_t out_num_triangles = 0;

    int rc = prc_api_mesh_weld_and_split(
        ctx.raw(), positions.data(), static_cast<uint32_t>(positions.size() / 3),
        tri_indices.data(), static_cast<uint32_t>(tri_indices.size() / 3), tol,
        &out_positions, &out_num_positions, &out_tri_indices, &out_num_triangles);
    if (rc != 0)
        throw std::runtime_error("prc_api_mesh_weld_and_split failed");

    py::array_t<double> pos_arr({ static_cast<py::ssize_t>(out_num_positions), static_cast<py::ssize_t>(3) });
    if (out_num_positions > 0 && out_positions)
        std::memcpy(pos_arr.mutable_data(), out_positions, static_cast<size_t>(out_num_positions) * 3 * sizeof(double));

    py::array_t<uint32_t> tri_arr({ static_cast<py::ssize_t>(out_num_triangles), static_cast<py::ssize_t>(3) });
    if (out_num_triangles > 0 && out_tri_indices)
        std::memcpy(tri_arr.mutable_data(), out_tri_indices, static_cast<size_t>(out_num_triangles) * 3 * sizeof(uint32_t));

    prc_api_mesh_weld_and_split_free(ctx.raw(), out_positions, out_tri_indices);
    return py::make_tuple(std::move(pos_arr), std::move(tri_arr));
}

static std::vector<OwnedWriteTessellation> parse_write_tessellations(const py::sequence &tess_entries)
{
    if (py::len(tess_entries) == 0)
        throw std::runtime_error("tess_entries must contain at least one tessellation");

    std::vector<OwnedWriteTessellation> out;
    out.reserve(static_cast<size_t>(py::len(tess_entries)));
    for (py::handle h : tess_entries) {
        out.push_back(parse_write_tessellation(py::cast<py::dict>(h)));
    }
    return out;
}

static void context_write_prc_file(
    Context &ctx,
    const std::string &filename,
    const std::string &model_name,
    const py::dict &root,
    const py::sequence &tess_entries)
{
    std::vector<OwnedWriteTessellation> tess_owned = parse_write_tessellations(tess_entries);
    std::vector<prc_api_write_tessellation> tess_raw;
    tess_raw.reserve(tess_owned.size());
    for (const auto &t : tess_owned)
        tess_raw.push_back(t.tess);

    std::unique_ptr<OwnedWriteNode> root_owned = parse_write_node(root);
    const char *model_name_c = model_name.empty() ? nullptr : model_name.c_str();

    int code = prc_api_write_prc_file(
        ctx.raw(),
        filename.c_str(),
        model_name_c,
        &root_owned->node,
        tess_raw.data(),
        static_cast<uint32_t>(tess_raw.size()));

    if (code != 0)
        throw std::runtime_error("prc_api_write_prc_file failed");
}

static py::bytes context_write_prc_buffer(
    Context &ctx,
    const std::string &model_name,
    const py::dict &root,
    const py::sequence &tess_entries)
{
    std::vector<OwnedWriteTessellation> tess_owned = parse_write_tessellations(tess_entries);
    std::vector<prc_api_write_tessellation> tess_raw;
    tess_raw.reserve(tess_owned.size());
    for (const auto &t : tess_owned)
        tess_raw.push_back(t.tess);

    std::unique_ptr<OwnedWriteNode> root_owned = parse_write_node(root);
    const char *model_name_c = model_name.empty() ? nullptr : model_name.c_str();

    uint8_t *buf = nullptr;
    size_t out_size = 0;
    int code = prc_api_write_prc_buffer(
        ctx.raw(),
        model_name_c,
        &root_owned->node,
        tess_raw.data(),
        static_cast<uint32_t>(tess_raw.size()),
        &buf,
        &out_size);

    if (code != 0)
        throw std::runtime_error("prc_api_write_prc_buffer failed");

    py::bytes out(reinterpret_cast<const char*>(buf), out_size);
    prc_api_write_prc_buffer_free(ctx.raw(), buf);
    return out;
}

static py::object context_write_bounds(
    Context &ctx,
    const py::dict &root,
    const py::sequence &tess_entries)
{
    std::vector<OwnedWriteTessellation> tess_owned = parse_write_tessellations(tess_entries);
    std::vector<prc_api_write_tessellation> tess_raw;
    tess_raw.reserve(tess_owned.size());
    for (const auto &t : tess_owned)
        tess_raw.push_back(t.tess);

    std::unique_ptr<OwnedWriteNode> root_owned = parse_write_node(root);
    double min_out[3] = { 0.0, 0.0, 0.0 };
    double max_out[3] = { 0.0, 0.0, 0.0 };
    uint8_t has_bounds = 0;

    int code = prc_api_write_bounds(
        ctx.raw(), &root_owned->node, tess_raw.data(),
        static_cast<uint32_t>(tess_raw.size()), min_out, max_out, &has_bounds);
    if (code != 0)
        throw std::runtime_error("prc_api_write_bounds failed");
    if (!has_bounds)
        return py::none();

    return py::make_tuple(
        py::make_tuple(min_out[0], min_out[1], min_out[2]),
        py::make_tuple(max_out[0], max_out[1], max_out[2]));
}

static py::dict pdf_view_from_bounds_py(const py::sequence &min_seq, const py::sequence &max_seq)
{
    if (py::len(min_seq) != 3 || py::len(max_seq) != 3)
        throw std::invalid_argument("min and max must each have 3 elements");

    double min_pt[3] = { py::cast<double>(min_seq[0]), py::cast<double>(min_seq[1]), py::cast<double>(min_seq[2]) };
    double max_pt[3] = { py::cast<double>(max_seq[0]), py::cast<double>(max_seq[1]), py::cast<double>(max_seq[2]) };
    prc_pdf_view_spec view{};
    prc_api_pdf_view_from_bounds(min_pt, max_pt, &view);

    py::dict d;
    d["name"] = py::str(safe_string(view.name));
    d["eye"] = py::make_tuple(view.eye[0], view.eye[1], view.eye[2]);
    d["target"] = py::make_tuple(view.target[0], view.target[1], view.target[2]);
    d["up"] = py::make_tuple(view.up[0], view.up[1], view.up[2]);
    d["is_default"] = view.is_default != 0;
    return d;
}

static void context_pdf_embed_prc(
    Context &ctx,
    const std::string &pdf_path,
    const py::bytes &prc_bytes,
    py::object options_obj)
{
    std::string prc = py::cast<std::string>(prc_bytes);

    std::vector<prc_pdf_view_spec> views_storage;
    std::vector<std::string> view_names_storage;
    prc_pdf_write_options options = {};
    const prc_pdf_write_options *options_ptr = nullptr;

    if (!options_obj.is_none()) {
        py::dict d = py::cast<py::dict>(options_obj);
        options_ptr = &options;

        if (d.contains(py::str("page_width_pt")))
            options.page_width_pt = py::cast<double>(d[py::str("page_width_pt")]);
        if (d.contains(py::str("page_height_pt")))
            options.page_height_pt = py::cast<double>(d[py::str("page_height_pt")]);
        if (d.contains(py::str("margin_pt")))
            options.margin_pt = py::cast<double>(d[py::str("margin_pt")]);

        if (d.contains(py::str("views")) && !d[py::str("views")].is_none()) {
            py::sequence views = py::cast<py::sequence>(d[py::str("views")]);
            views_storage.reserve(static_cast<size_t>(py::len(views)));
            view_names_storage.reserve(static_cast<size_t>(py::len(views)));

            for (py::handle vh : views) {
                py::dict vd = py::cast<py::dict>(vh);
                prc_pdf_view_spec v = {};

                if (vd.contains(py::str("name")) && !vd[py::str("name")].is_none()) {
                    view_names_storage.push_back(py::cast<std::string>(vd[py::str("name")]));
                } else {
                    view_names_storage.push_back(std::string());
                }

                auto set_vec3_from_dict = [&](const char *key, double out[3]) {
                    py::sequence seq = py::cast<py::sequence>(vd[py::str(key)]);
                    if (py::len(seq) != 3)
                        throw std::runtime_error(std::string("view ") + key + " must have 3 elements");
                    out[0] = py::cast<double>(seq[0]);
                    out[1] = py::cast<double>(seq[1]);
                    out[2] = py::cast<double>(seq[2]);
                };

                set_vec3_from_dict("eye", v.eye);
                set_vec3_from_dict("target", v.target);
                set_vec3_from_dict("up", v.up);

                if (vd.contains(py::str("is_default")))
                    v.is_default = py::cast<bool>(vd[py::str("is_default")]) ? 1 : 0;

                views_storage.push_back(v);
            }

            for (size_t i = 0; i < views_storage.size(); ++i) {
                if (!view_names_storage[i].empty())
                    views_storage[i].name = view_names_storage[i].c_str();
            }

            if (!views_storage.empty()) {
                options.views = views_storage.data();
                options.num_views = static_cast<uint32_t>(views_storage.size());
            }
        }
    }

    int code = prc_api_pdf_embed_prc(
        ctx.raw(),
        pdf_path.c_str(),
        reinterpret_cast<const uint8_t*>(prc.data()),
        prc.size(),
        options_ptr);

    if (code != 0)
        throw std::runtime_error("prc_api_pdf_embed_prc failed");
}

struct PySceneInstance {
    int kind = 0;
    std::string name;
    std::string product_name;
    std::string part_name;
    std::string markup_name;
    int tess_type = 0;
    bool visible = true;
    bool is_removed = false;
    bool has_bounds = false;
    std::array<double, 3> bbox_min{ {0.0, 0.0, 0.0} };
    std::array<double, 3> bbox_max{ {0.0, 0.0, 0.0} };
    std::array<double, 16> world_transform{ {
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        0.0, 0.0, 0.0, 1.0
    } };
    py::array_t<float> positions;
    py::array_t<float> normals;
    py::array_t<float> colors;
    py::array_t<float> uvs;
    py::list primitives;
    py::list face_materials;
    py::dict node_path;
    py::dict parent_product_path;

    py::array_t<double> transform_matrix() const {
        // Return a (4, 4) row-major-indexed NumPy array representing the
        // column-major 4x4 transform so standard `pts @ M[:3, :3].T + M[:3, 3]`
        // or homogeneous `M @ [x, y, z, 1]` math works intuitively in Python.
        py::array_t<double> mat({ static_cast<py::ssize_t>(4), static_cast<py::ssize_t>(4) });
        auto buf = mat.mutable_unchecked<2>();
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                buf(row, col) = world_transform[col * 4 + row];
            }
        }
        return mat;
    }

    py::tuple bounds_tuple() const {
        return py::make_tuple(
            py::make_tuple(bbox_min[0], bbox_min[1], bbox_min[2]),
            py::make_tuple(bbox_max[0], bbox_max[1], bbox_max[2])
        );
    }

    std::string repr() const {
        return "SceneInstance(name='" + name + "', kind=" + std::to_string(kind) +
            ", vertices=" + std::to_string(positions.shape(0)) + ")";
    }
};

static py::dict material_struct_to_dict(const prc_api_material &mat) {
    py::dict d;
    d["emissive"] = py::make_tuple(mat.emissive[0], mat.emissive[1], mat.emissive[2]);
    d["diffuse"] = py::make_tuple(mat.diffuse[0], mat.diffuse[1], mat.diffuse[2]);
    d["specular"] = py::make_tuple(mat.specular[0], mat.specular[1], mat.specular[2]);
    d["ambient"] = py::make_tuple(mat.ambient[0], mat.ambient[1], mat.ambient[2]);
    d["shininess"] = mat.shininess;
    d["emissive_alpha"] = mat.emissive_alpha;
    d["diffuse_alpha"] = mat.diffuse_alpha;
    d["specular_alpha"] = mat.specular_alpha;
    d["ambient_alpha"] = mat.ambient_alpha;
    return d;
}

static int python_walk_scene_visitor(
    prc_context *ctx,
    prc_api_data data,
    const prc_api_scene_instance *inst,
    void *user_data)
{
    auto *out_list = static_cast<std::vector<PySceneInstance> *>(user_data);
    PySceneInstance item;

    item.kind = static_cast<int>(inst->kind);
    item.product_name = inst->product ? safe_string(inst->product->name) : std::string();
    item.part_name = inst->part ? safe_string(inst->part->name) : std::string();
    item.markup_name = inst->markup ? safe_string(inst->markup->name) : std::string();

    if (inst->kind == PRC_API_SCENE_ITEM_MARKUP && !item.markup_name.empty()) {
        item.name = item.markup_name;
    }
    else if (!item.part_name.empty()) {
        item.name = item.part_name;
    }
    else {
        item.name = item.product_name;
    }

    item.visible = inst->visible != 0;
    item.is_removed = inst->is_removed != 0;
    item.has_bounds = inst->has_bounds != 0;
    for (int i = 0; i < 3; ++i) {
        item.bbox_min[i] = inst->world_bbox_min[i];
        item.bbox_max[i] = inst->world_bbox_max[i];
    }
    for (int i = 0; i < 16; ++i) {
        item.world_transform[i] = inst->world_transform.matrix[i];
    }
    item.node_path = pdf_node_path_to_python(inst->node_path);
    item.parent_product_path = pdf_node_path_to_python(inst->parent_product_path);

    const prc_api_tess *tess = inst->tess;
    if (tess != nullptr) {
        item.tess_type = static_cast<int>(tess->type);

        // Copy vertex buffer into owned NumPy arrays so they remain valid
        // after prc_api_walk_scene releases temporary C tessellation buffers.
        const size_t nverts = tess->tess_vertices.vertices ? tess->tess_vertices.num_vertices : 0;
        item.positions = py::array_t<float>({ static_cast<py::ssize_t>(nverts), static_cast<py::ssize_t>(3) });
        item.normals = py::array_t<float>({ static_cast<py::ssize_t>(nverts), static_cast<py::ssize_t>(3) });
        item.colors = py::array_t<float>({ static_cast<py::ssize_t>(nverts), static_cast<py::ssize_t>(4) });
        item.uvs = py::array_t<float>({ static_cast<py::ssize_t>(nverts), static_cast<py::ssize_t>(2) });

        auto pos_mut = item.positions.mutable_unchecked<2>();
        auto norm_mut = item.normals.mutable_unchecked<2>();
        auto col_mut = item.colors.mutable_unchecked<2>();
        auto uv_mut = item.uvs.mutable_unchecked<2>();

        for (size_t v = 0; v < nverts; ++v) {
            const prc_api_vertex &vert = tess->tess_vertices.vertices[v];
            pos_mut(v, 0) = vert.position[0];
            pos_mut(v, 1) = vert.position[1];
            pos_mut(v, 2) = vert.position[2];

            norm_mut(v, 0) = vert.normal[0];
            norm_mut(v, 1) = vert.normal[1];
            norm_mut(v, 2) = vert.normal[2];

            col_mut(v, 0) = vert.color[0];
            col_mut(v, 1) = vert.color[1];
            col_mut(v, 2) = vert.color[2];
            col_mut(v, 3) = vert.color[3];

            uv_mut(v, 0) = vert.uv[0];
            uv_mut(v, 1) = vert.uv[1];
        }

        // Extract graphics primitives & per-face materials
        const uint32_t face_limit = (tess->type == PRC_API_TESS_3D_Compressed)
            ? std::min<uint32_t>(static_cast<uint32_t>(tess->num_faces), 1u)
            : static_cast<uint32_t>(tess->num_faces);

        if (tess->type == PRC_API_TESS_3D_Wire || tess->type == PRC_API_TESS_MarkUp) {
            const size_t nprims = prc_api_get_num_graphics_primitives(ctx, data, tess);
            for (size_t p = 0; p < nprims; ++p) {
                prc_api_graphic_primitive prim{};
                if (prc_api_get_graphics_primitive(ctx, data, tess, 0, p, &prim) == 0 &&
                    prim.indices && prim.num_indices > 0) {
                    py::array_t<uint32_t> idx_arr(static_cast<py::ssize_t>(prim.num_indices));
                    std::memcpy(idx_arr.mutable_data(), prim.indices, prim.num_indices * sizeof(uint32_t));
                    py::dict pd;
                    pd["face_index"] = 0;
                    pd["type"] = static_cast<int>(prim.type);
                    pd["indices"] = std::move(idx_arr);
                    item.primitives.append(std::move(pd));
                }
            }
            py::dict md;
            md["face_index"] = 0;
            md["is_material"] = tess->is_material != 0;
            md["has_transparency"] = tess->has_transparency != 0;
            md["material"] = material_struct_to_dict(tess->tess_material);
            item.face_materials.append(std::move(md));
        }
        else if (tess->tess_faces != nullptr) {
            for (uint32_t f = 0; f < face_limit; ++f) {
                if (prc_api_skip_face(ctx, tess, f)) {
                    continue;
                }
                const prc_api_face &face = tess->tess_faces[f];
                for (size_t p = 0; p < face.num_graphic_primitives; ++p) {
                    prc_api_graphic_primitive prim{};
                    if (prc_api_get_graphics_primitive(ctx, data, tess, f, p, &prim) == 0 &&
                        prim.indices && prim.num_indices > 0) {
                        py::array_t<uint32_t> idx_arr(static_cast<py::ssize_t>(prim.num_indices));
                        std::memcpy(idx_arr.mutable_data(), prim.indices, prim.num_indices * sizeof(uint32_t));
                        py::dict pd;
                        pd["face_index"] = f;
                        pd["type"] = static_cast<int>(prim.type);
                        pd["indices"] = std::move(idx_arr);
                        item.primitives.append(std::move(pd));
                    }
                }

                prc_api_material resolved_mat{};
                bool has_mat = prc_api_face_is_material(ctx, tess, f) != 0;
                if (has_mat) {
                    prc_api_get_face_material(ctx, tess, &resolved_mat, f);
                }
                else {
                    resolved_mat = face.material;
                }
                py::dict md;
                md["face_index"] = f;
                md["is_material"] = has_mat;
                md["has_transparency"] = face.has_transparency != 0;
                md["material"] = material_struct_to_dict(resolved_mat);
                item.face_materials.append(std::move(md));
            }
        }
    }

    out_list->push_back(std::move(item));
    return 0;
}

class Document;

class ModelNode {
public:
    ModelNode(std::shared_ptr<Document> owner, prc_api_product* node)
        : owner_(std::move(owner)), node_(node) {
        children_.reserve(node_->num_children);
        for (size_t i = 0; i < node_->num_children; ++i) {
            children_.push_back(std::make_shared<ModelNode>(owner_, &node_->children[i]));
        }
    }

    std::string name() const {
        return node_->name ? std::string(node_->name) : std::string();
    }

    bool is_model() const {
        return node_->is_model != 0;
    }

    uint32_t node_type() const {
        return static_cast<uint32_t>(node_->type);
    }

    uint32_t num_children() const {
        return static_cast<uint32_t>(node_->num_children);
    }

    py::list children() const {
        py::list result;
        for (const auto& child : children_) {
            result.append(child);
        }
        return result;
    }

    uint32_t num_markups() const {
        return node_->num_markups;
    }

    bool has_part() const {
        return node_->part != nullptr;
    }

    std::string part_name() const {
        return node_->part ? safe_string(node_->part->name) : std::string();
    }

    bool part_name_same_as_product() const {
        return node_->part ? (node_->part->name_same_as_product != 0) : false;
    }

    py::list attributes() const {
        return attributes_to_python(&node_->attributes);
    }

    py::list part_attributes() const {
        return node_->part ? attributes_to_python(&node_->part->attributes) : py::list();
    }

    /* This node's own placement, relative to its parent: 16 doubles,
       column-major, or None when it has none (identity). */
    py::object location() const {
        if (!node_->location_set || node_->location.is_identity) {
            return py::none();
        }
        py::list m;
        for (int i = 0; i < 16; ++i) {
            m.append(node_->location.matrix[i]);
        }
        return std::move(m);
    }

    uint32_t behavior_bit_field1() const {
        return node_->behavior_bit_field1;
    }

    uint32_t behavior_bit_field2() const {
        return node_->behavior_bit_field2;
    }

    /* PRC_GRAPHICS_Removed (0x2000): 0x20 in behavior_bit_field2 */
    bool is_removed() const {
        return (node_->behavior_bit_field2 & 0x20) != 0;
    }

    bool visible() const {
        return node_->visible != 0;
    }

    prc_api_product *raw() const {
        return node_;
    }

    py::object part_item_tree() const;  /* defined after Document */

    std::string repr() const {
        return "ModelNode(name='" + name() + "', children=" + std::to_string(num_children()) + ")";
    }

private:
    std::shared_ptr<Document> owner_;
    prc_api_product* node_;
    std::vector<std::shared_ptr<ModelNode>> children_;
};

class View {
public:
    View(std::string name, std::array<double, 16> matrix, double camera_z)
        : name_(std::move(name)), matrix_(matrix), camera_z_(camera_z) {}

    const std::string& name() const {
        return name_;
    }

    const std::array<double, 16>& matrix() const {
        return matrix_;
    }

    double camera_z() const {
        return camera_z_;
    }

private:
    std::string name_;
    std::array<double, 16> matrix_;
    double camera_z_;
};

class Document : public std::enable_shared_from_this<Document> {
public:
    Document(std::shared_ptr<Context> owner, prc_api_data data)
        : owner_(std::move(owner)), data_(data) {}

    ~Document() {
        if (data_ && owner_ && owner_->raw()) {
            prc_api_release_data(
                owner_->raw(),
                data_,
                tessellations_.empty() ? nullptr : tessellations_.data(),
                num_tessellations_,
                line_tessellations_.empty() ? nullptr : line_tessellations_.data(),
                static_cast<uint32_t>(line_tessellations_.size()),
                num_exact_geom_tessellations_ == 0 ? nullptr : (tessellations_.data() + exact_geom_offset_),
                num_exact_geom_tessellations_,
                model_tree_);
            data_ = nullptr;
            model_tree_ = nullptr;
        }
    }

    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    Document(Document&& other) noexcept
        : owner_(std::move(other.owner_)), data_(other.data_), model_tree_(other.model_tree_), num_parts_(other.num_parts_), num_products_(other.num_products_), num_markups_(other.num_markups_), tessellations_(std::move(other.tessellations_)), line_tessellations_(std::move(other.line_tessellations_)), tess_faces_storage_(std::move(other.tess_faces_storage_)), line_tess_faces_storage_(std::move(other.line_tess_faces_storage_)), line_tess_map_(std::move(other.line_tess_map_)), exact_geom_shells_storage_(std::move(other.exact_geom_shells_storage_)), exact_geom_faces_storage_(std::move(other.exact_geom_faces_storage_)), exact_geom_merged_vertices_storage_(std::move(other.exact_geom_merged_vertices_storage_)), exact_geom_only_(other.exact_geom_only_), tessellation_initialized_(other.tessellation_initialized_), num_tessellations_(other.num_tessellations_), num_line_tessellations_(other.num_line_tessellations_), num_exact_geom_tessellations_(other.num_exact_geom_tessellations_), scene_walked_(other.scene_walked_),exact_geom_offset_(other.exact_geom_offset_) {
        other.data_ = nullptr;
        other.model_tree_ = nullptr;
        other.tessellation_initialized_ = false;
        other.num_tessellations_ = 0;
        other.num_line_tessellations_ = 0;
        other.num_exact_geom_tessellations_ = 0;
        other.exact_geom_offset_ = 0;
        other.scene_walked_ = false;
    }

    Document& operator=(Document&& other) noexcept {
        if (this != &other) {
            if (data_ && owner_ && owner_->raw()) {
                prc_api_release_data(
                    owner_->raw(),
                    data_,
                    tessellations_.empty() ? nullptr : tessellations_.data(),
                    num_tessellations_,
                    line_tessellations_.empty() ? nullptr : line_tessellations_.data(),
                    static_cast<uint32_t>(line_tessellations_.size()),
                    num_exact_geom_tessellations_ == 0 ? nullptr : (tessellations_.data() + exact_geom_offset_),
                    num_exact_geom_tessellations_,
                    model_tree_);
            }
            owner_ = std::move(other.owner_);
            data_ = other.data_;
            model_tree_ = other.model_tree_;
            num_parts_ = other.num_parts_;
            num_products_ = other.num_products_;
            num_markups_ = other.num_markups_;
            tessellations_ = std::move(other.tessellations_);
            line_tessellations_ = std::move(other.line_tessellations_);
            tess_faces_storage_ = std::move(other.tess_faces_storage_);
            line_tess_faces_storage_ = std::move(other.line_tess_faces_storage_);
            line_tess_map_ = std::move(other.line_tess_map_);
            exact_geom_shells_storage_ = std::move(other.exact_geom_shells_storage_);
            exact_geom_faces_storage_ = std::move(other.exact_geom_faces_storage_);
            exact_geom_merged_vertices_storage_ = std::move(other.exact_geom_merged_vertices_storage_);
            exact_geom_only_ = other.exact_geom_only_;
            tessellation_initialized_ = other.tessellation_initialized_;
            scene_walked_ = other.scene_walked_;
            num_tessellations_ = other.num_tessellations_;
            num_line_tessellations_ = other.num_line_tessellations_;
            num_exact_geom_tessellations_ = other.num_exact_geom_tessellations_;
            exact_geom_offset_ = other.exact_geom_offset_;
            other.data_ = nullptr;
            other.model_tree_ = nullptr;
            other.tessellation_initialized_ = false;
            other.scene_walked_ = false;
            other.num_tessellations_ = 0;
            other.num_line_tessellations_ = 0;
            other.num_exact_geom_tessellations_ = 0;
            other.exact_geom_offset_ = 0;
        }
        return *this;
    }

    prc_context* raw() const {
        return owner_->raw();
    }

    /* Counts the tessellations once (prc_api_get_number_tessellations),
       which is what gives each part and item its part_detail_index */
    void ensure_tessellations_counted() {
        initialize_tessellations();
    }

    /* The matrix of a part's or representation item's local coordinate
       system (prc_api_get_local_coordinate_system): 16 doubles,
       column-major, or None when there is none. */
    py::object local_coordinate_system(uint32_t file_index, uint32_t biased_index) const {
        if (!data_ || biased_index == 0) {
            return py::none();
        }
        prc_api_transform t;
        if (prc_api_get_local_coordinate_system(owner_->raw(), data_, file_index, biased_index, &t) != 0) {
            return py::none();
        }
        py::list m;
        for (int i = 0; i < 16; ++i) {
            m.append(t.matrix[i]);
        }
        return std::move(m);
    }

    void print_error_stack() const {
        owner_->print_error_stack();
    }

    bool is_open() const {
        return data_ != nullptr;
    }

    bool written_by_nanoprc() const {
        return prc_api_written_by_nanoprc(owner_->raw(), data_) != 0;
    }

    py::object item_placement(const prc_api_part *item) const {
        if (!data_ || !item) {
            return py::none();
        }
        prc_api_transform t{};
        if (prc_api_get_item_placement(owner_->raw(), data_, item, &t) != 0 || t.is_identity) {
            return py::none();
        }
        py::list m;
        for (int i = 0; i < 16; ++i) {
            m.append(t.matrix[i]);
        }
        return std::move(m);
    }

    py::dict find_node_by_pdf_name(const std::string &pdf_n_str) {
        if (!model_tree_) {
            throw std::runtime_error("Model tree must be created before matching PDF node names");
        }
        prc_api_pdf_node_match match{};
        ensure_tessellations_counted();
        int rc = prc_api_find_node_by_pdf_name(owner_->raw(), model_tree_, pdf_n_str.c_str(), &match);
        if (rc != 0) {
            throw std::runtime_error("prc_api_find_node_by_pdf_name failed");
        }

        py::dict result;
        result["kind"] = py::int_(static_cast<int>(match.kind));
        result["product"] = match.product
            ? py::cast(std::make_shared<ModelNode>(shared_from_this(), match.product))
            : py::none();
        result["part_name"] = (match.part && match.part->name)
            ? py::object(lenient_str(match.part->name))
            : py::none();
        result["tess_index"] = (match.part && match.part->biased_tess_index > 0)
            ? py::cast(match.part->part_detail_index)
            : py::none();
        result["markup_name"] = (match.markup && match.markup->name)
            ? py::object(lenient_str(match.markup->name))
            : py::none();
        return result;
    }

    uint32_t number_of_views() const {
        return prc_api_get_number_of_view(owner_->raw(), data_);
    }

    View get_view(uint32_t view_index) const {
        prc_api_view view_data{};
        int result = prc_api_get_view(owner_->raw(), data_, view_index, &view_data);
        if (result != 0) {
            throw std::runtime_error("prc_api_get_view failed");
        }

        // The library returns the 3DView /C2W: 12 doubles, four columns of
        // three. Lay them out as a column-major 4x4 with (0, 0, 0, 1) as the
        // bottom row, as the viewer does.
        std::array<double, 16> matrix_array{};
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 3; ++r) {
                matrix_array[c * 4 + r] = view_data.camera_to_world_matrix[c * 3 + r];
            }
        }
        matrix_array[15] = 1.0;

        return View(view_data.external_name ? std::string(view_data.external_name) : std::string(),
                    matrix_array, view_data.center_orbit_z);
    }

    py::tuple prepare_model_tree() {
        uint32_t num_parts = 0;
        uint32_t num_products = 0;
        uint32_t num_markups = 0;
        int result = prc_api_prep_model_tree(owner_->raw(), data_, &num_parts, &num_products, &num_markups);
        if (result != 0) {
            throw std::runtime_error("prc_api_prep_model_tree failed");
        }
        num_parts_ = num_parts;
        num_products_ = num_products;
        num_markups_ = num_markups;
        return py::make_tuple(num_parts, num_products, num_markups);
    }

    bool has_model_tree() const {
        return model_tree_ != nullptr;
    }

    /* When set, tessellation is always (re)built from exact geometry, even for
       RIs that also have stored tessellation data -- useful for debugging the
       exact geometry tessellation path in isolation. Must be set before the
       first call that triggers tessellation initialization. */
    void set_exact_geom_only(bool value) {
        if (tessellation_initialized_ && value != exact_geom_only_) {
            throw std::runtime_error("set_exact_geom_only must be called before tessellations are accessed");
        }
        exact_geom_only_ = value;
    }

    bool exact_geom_only() const {
        return exact_geom_only_;
    }

    std::shared_ptr<ModelNode> create_model_tree() {
        if (scene_walked_) {
            throw std::runtime_error("Cannot build model tree or tessellations after walk_scene() has consumed the document");
        }
        if (!model_tree_) {
            if (num_parts_ == 0 && num_products_ == 0 && num_markups_ == 0) {
                prepare_model_tree();
            }

            prc_api_product* root = nullptr;
            int result = prc_api_create_model_tree(owner_->raw(), data_, &root, num_parts_, num_products_, num_markups_);
            if (result != 0 || !root) {
                throw std::runtime_error("prc_api_create_model_tree failed");
            }
            model_tree_ = root;
        }
        return std::make_shared<ModelNode>(shared_from_this(), model_tree_);
    }

    py::tuple walk_scene(
        bool include_hidden = false,
        bool include_extra_wires = false,
        bool include_markups = false,
        bool exact_geom_only = false)
    {
        if (!data_ || !owner_ || !owner_->raw()) {
            throw std::runtime_error("Document is not open");
        }
        if (scene_walked_ || tessellation_initialized_ || model_tree_ != nullptr) {
            throw std::runtime_error(
                "walk_scene() must be called on a freshly opened Document before create_model_tree() or tessellation accessors");
        }

        prc_api_walk_options opts{};
        opts.include_hidden = include_hidden ? 1 : 0;
        opts.include_extra_wires = include_extra_wires ? 1 : 0;
        opts.include_markups = include_markups ? 1 : 0;
        opts.exact_geom_only = (exact_geom_only || exact_geom_only_) ? 1 : 0;

        std::vector<PySceneInstance> instances;
        double scene_min[3] = { 0.0, 0.0, 0.0 };
        double scene_max[3] = { 0.0, 0.0, 0.0 };
        uint8_t has_bounds = 0;

        int rc = prc_api_walk_scene(
            owner_->raw(),
            data_,
            &opts,
            &python_walk_scene_visitor,
            &instances,
            scene_min,
            scene_max,
            &has_bounds);

        if (rc < 0) {
            throw std::runtime_error("prc_api_walk_scene failed");
        }
        
        scene_walked_ = true;

        py::list py_instances;
        for (auto &inst : instances) {
            py_instances.append(std::move(inst));
        }

        py::object bounds_obj = py::none();
        if (has_bounds) {
            bounds_obj = py::make_tuple(
                py::make_tuple(scene_min[0], scene_min[1], scene_min[2]),
                py::make_tuple(scene_max[0], scene_max[1], scene_max[2]));
        }

        return py::make_tuple(std::move(py_instances), std::move(bounds_obj));
    }

    py::tuple tessellation_counts() {
        if (!model_tree_) {
            throw std::runtime_error("Model tree must be created before requesting tessellation counts");
        }
        initialize_tessellations();
        return py::make_tuple(num_tessellations_, num_line_tessellations_);
    }

    uint32_t exact_geometry_tessellation_count() {
        initialize_tessellations();
        return num_exact_geom_tessellations_;
    }

    uint32_t number_of_faces(uint32_t tess_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);
        return static_cast<uint32_t>(tess.num_faces);
    }

    uint32_t tessellation_vertex_count(uint32_t tess_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);
        return static_cast<uint32_t>(tess.tess_vertices.num_vertices);
    }

    py::array tessellation_vertex_positions(uint32_t tess_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);
        py::object owner = py::cast(shared_from_this());
        return make_float_array_from_vertex_field(
            tess.tess_vertices,
            tess.tess_vertices.vertices ? tess.tess_vertices.vertices[0].position : nullptr,
            3,
            owner);
    }

    py::array tessellation_vertex_normals(uint32_t tess_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);
        py::object owner = py::cast(shared_from_this());
        return make_float_array_from_vertex_field(
            tess.tess_vertices,
            tess.tess_vertices.vertices ? tess.tess_vertices.vertices[0].normal : nullptr,
            3,
            owner);
    }

    py::array tessellation_vertex_colors(uint32_t tess_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);
        py::object owner = py::cast(shared_from_this());
        return make_float_array_from_vertex_field(
            tess.tess_vertices,
            tess.tess_vertices.vertices ? tess.tess_vertices.vertices[0].color : nullptr,
            4,
            owner);
    }

    py::array tessellation_vertex_uvs(uint32_t tess_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);
        py::object owner = py::cast(shared_from_this());
        return make_float_array_from_vertex_field(
            tess.tess_vertices,
            tess.tess_vertices.vertices ? tess.tess_vertices.vertices[0].uv : nullptr,
            2,
            owner);
    }

    py::dict tessellation_info(uint32_t tess_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);

        py::dict result;
        result["name"] = py::str(safe_string(tess.name));
        result["type"] = py::int_(static_cast<int>(tess.type));
        result["tess_index"] = py::int_(tess.tess_index);
        result["part_index"] = py::int_(tess.part_index);
        result["product_index"] = py::int_(tess.product_index);
        result["mark_up_index"] = py::int_(tess.mark_up_index);
        return result;
    }

    py::dict exact_geometry_tessellation_info(uint32_t exact_tess_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_exact_geometry_tessellation(exact_tess_index);
        const std::vector<prc_api_vertex>& vertices = get_exact_geometry_merged_vertices(exact_tess_index);

        py::dict result;
        result["index"] = py::int_(exact_tess_index);
        result["type"] = py::int_(static_cast<int>(tess.type));
        result["vertex_count"] = py::int_(static_cast<uint32_t>(vertices.size()));
        return result;
    }

    prc_api_tess_vertex_buffer get_face_vertex_buffer(uint32_t tess_index, uint32_t face_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);
        prc_api_vertex* vertices = nullptr;
        uint32_t num_vertices = 0;
        int result = prc_api_get_face_vertices(owner_->raw(), &tess, face_index, &num_vertices, &vertices);
        if (result != 0) {
            throw std::runtime_error("prc_api_get_face_vertices failed");
        }

        prc_api_tess_vertex_buffer face_vertices;
        face_vertices.num_vertices = num_vertices;
        face_vertices.capacity = num_vertices;
        face_vertices.vertices = vertices;
        return face_vertices;
    }

    uint32_t face_vertex_count(uint32_t tess_index, uint32_t face_index) {
        prc_api_tess_vertex_buffer face_vertices = get_face_vertex_buffer(tess_index, face_index);
        return static_cast<uint32_t>(face_vertices.num_vertices);
    }

    py::array face_vertex_positions(uint32_t tess_index, uint32_t face_index) {
        prc_api_tess_vertex_buffer face_vertices = get_face_vertex_buffer(tess_index, face_index);
        py::object owner = py::cast(shared_from_this());
        return make_float_array_from_vertex_field(
            face_vertices,
            face_vertices.vertices ? face_vertices.vertices[0].position : nullptr,
            3,
            owner);
    }

    py::array face_vertex_normals(uint32_t tess_index, uint32_t face_index) {
        prc_api_tess_vertex_buffer face_vertices = get_face_vertex_buffer(tess_index, face_index);
        py::object owner = py::cast(shared_from_this());
        return make_float_array_from_vertex_field(
            face_vertices,
            face_vertices.vertices ? face_vertices.vertices[0].normal : nullptr,
            3,
            owner);
    }

    py::list face_vertices(uint32_t tess_index, uint32_t face_index) {
        py::array positions = face_vertex_positions(tess_index, face_index);
        py::list result;
        auto buf = positions.request();
        const float* data = static_cast<const float*>(buf.ptr);
        for (size_t i = 0; i < static_cast<size_t>(buf.shape[0]); ++i) {
            result.append(py::make_tuple(
                data[i * 3 + 0],
                data[i * 3 + 1],
                data[i * 3 + 2]
            ));
        }
        return result;
    }

    py::dict face_material(uint32_t tess_index, uint32_t face_index) {
        initialize_tessellations();
        const prc_api_face& face = get_face(get_tessellation(tess_index), face_index);
        py::object owner = py::cast(shared_from_this());
        py::dict material;
        std::vector<py::ssize_t> material_shape = {3};
        std::vector<py::ssize_t> material_strides = { static_cast<py::ssize_t>(sizeof(float)) };
        material["emissive"] = py::array(py::buffer_info(const_cast<float*>(face.material.emissive), sizeof(float), py::format_descriptor<float>::format(), 1, material_shape, material_strides), owner);
        material["diffuse"] = py::array(py::buffer_info(const_cast<float*>(face.material.diffuse), sizeof(float), py::format_descriptor<float>::format(), 1, material_shape, material_strides), owner);
        material["specular"] = py::array(py::buffer_info(const_cast<float*>(face.material.specular), sizeof(float), py::format_descriptor<float>::format(), 1, material_shape, material_strides), owner);
        material["ambient"] = py::array(py::buffer_info(const_cast<float*>(face.material.ambient), sizeof(float), py::format_descriptor<float>::format(), 1, material_shape, material_strides), owner);
        material["shininess"] = face.material.shininess;
        material["emissive_alpha"] = face.material.emissive_alpha;
        material["diffuse_alpha"] = face.material.diffuse_alpha;
        material["specular_alpha"] = face.material.specular_alpha;
        material["ambient_alpha"] = face.material.ambient_alpha;

        py::dict result;
        result["is_material"] = face.is_material != 0;
        result["has_transparency"] = face.has_transparency != 0;
        result["is_texture"] = face.is_texture != 0;
        result["material"] = material;
        result["texture"] = face.is_texture ? py::object(texture_to_python(face.texture, owner)) : py::none();
        return result;
    }

    py::list get_texture_layers(uint32_t tess_index, uint32_t face_index) {
        initialize_tessellations();
        const prc_api_face &face = get_face(get_tessellation(tess_index), face_index);
        py::list layers;
        if (!face.is_texture || face.texture.num_layers == 0) {
            return layers;
        }
        py::object owner = py::cast(shared_from_this());
        for (uint32_t i = 0; i < face.texture.num_layers; ++i) {
            prc_api_texture layer_out{};
            if (prc_api_get_texture_layer(owner_->raw(), &face.texture, i, &layer_out) != 0) {
                throw std::runtime_error("prc_api_get_texture_layer failed");
            }
            layers.append(texture_to_python(layer_out, owner));
        }
        return layers;
    }

    py::dict get_markup_line_block(uint32_t tess_index, uint32_t line_index) {
        initialize_tessellations();
        const prc_api_tess &tess = get_tessellation(tess_index);
        prc_api_markup_block block{};
        if (prc_api_get_markup_line_block(owner_->raw(), data_, &tess, line_index, &block) != 0) {
            throw std::runtime_error("prc_api_get_markup_line_block failed");
        }
        py::dict result;
        result["mode"] = static_cast<int>(block.mode);
        result["origin"] = py::make_tuple(block.origin[0], block.origin[1], block.origin[2]);
        return result;
    }

    size_t face_graphics_primitive_count(uint32_t tess_index, uint32_t face_index) {
        initialize_tessellations();
        const prc_api_face& face = get_face(get_tessellation(tess_index), face_index);
        return face.num_graphic_primitives;
    }

    py::dict get_graphics_primitive(uint32_t tess_index, uint32_t face_index, size_t primitive_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);
        prc_api_graphic_primitive primitive = {};
        int rc = prc_api_get_graphics_primitive(owner_->raw(), data_, &tess, face_index, primitive_index, &primitive);
        if (rc != 0) {
            throw std::runtime_error("prc_api_get_graphics_primitive failed");
        }
        py::dict result;
        result["type"] = static_cast<uint32_t>(primitive.type);
        result["indices"] = make_uint32_array(primitive.indices, primitive.num_indices, py::cast(shared_from_this()));
        return result;
    }

    uint32_t number_of_text_primitives(uint32_t tess_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);
        return static_cast<uint32_t>(tess.num_text_primitives);
    }

    py::dict get_text_primitive(uint32_t tess_index, uint32_t text_index) {
        initialize_tessellations();
        const prc_api_tess& tess = get_tessellation(tess_index);
        prc_api_text_primitive primitive = {};
        int rc = prc_api_get_text_primitive(owner_->raw(), data_, &tess, text_index, &primitive);
        if (rc != 0) {
            throw std::runtime_error("prc_api_get_text_primitive failed");
        }
        py::dict result;
        result["text"] = safe_string(primitive.text);
        result["text_height"] = primitive.text_height;
        result["text_width"] = primitive.text_width;
        result["origin"] = py::make_tuple(primitive.origin[0], primitive.origin[1], primitive.origin[2]);
        result["screen_offset"] = py::make_tuple(primitive.screen_offset[0], primitive.screen_offset[1]);
        result["screen_scale"] = primitive.screen_scale;
        py::array_t<double> color(4);
        auto color_buf = color.mutable_unchecked<1>();
        for (size_t i = 0; i < 4; ++i) {
            color_buf(i) = primitive.color[i];
        }
        result["color"] = std::move(color);
        result["mode"] = static_cast<uint32_t>(primitive.mode);
        return result;
    }

    uint32_t exact_geometry_vertex_count(uint32_t exact_tess_index) {
        initialize_tessellations();
        return static_cast<uint32_t>(get_exact_geometry_merged_vertices(exact_tess_index).size());
    }

    py::array exact_geometry_vertex_positions(uint32_t exact_tess_index) {
        initialize_tessellations();
        const std::vector<prc_api_vertex>& vertices = get_exact_geometry_merged_vertices(exact_tess_index);
        py::object owner = py::cast(shared_from_this());
        prc_api_tess_vertex_buffer buffer{ vertices.size(), vertices.size(), const_cast<prc_api_vertex*>(vertices.data()) };
        return make_float_array_from_vertex_field(
            buffer,
            buffer.vertices ? buffer.vertices[0].position : nullptr,
            3,
            owner);
    }

private:
    void initialize_tessellations() {

        if (scene_walked_) {
            throw std::runtime_error("Cannot build model tree or tessellations after walk_scene() has consumed the document");
        }

        if (tessellation_initialized_) {
            return;
        }

        if (!model_tree_) {
            create_model_tree();
        }

        uint32_t num_tess = 0;
        uint32_t num_line_tess = 0;
        uint32_t num_exact_geom_tess = 0;
        int result = prc_api_get_number_tessellations(owner_->raw(), data_, model_tree_, &num_tess, &num_line_tess, &num_exact_geom_tess, exact_geom_only_ ? 1 : 0);
        if (result != 0) {
            throw std::runtime_error("prc_api_get_number_tessellations failed");
        }

        num_tessellations_ = num_tess;
        num_line_tessellations_ = num_line_tess;

        uint32_t exact_geom_object_count = prc_api_get_number_exact_geom_objects(owner_->raw(), data_);
        num_exact_geom_tessellations_ = exact_geom_object_count;
        exact_geom_offset_ = num_tessellations_;

        tessellations_.assign(num_tessellations_ + num_exact_geom_tessellations_, prc_api_tess{});
        line_tessellations_.assign(num_line_tessellations_, prc_api_tess{});
        tess_faces_storage_.clear();
        tess_faces_storage_.reserve(num_tessellations_);
        line_tess_faces_storage_.clear();
        line_tess_faces_storage_.reserve(num_line_tessellations_);
        line_tess_map_.assign(num_tessellations_, -1);

        uint32_t line_tess_index = 0;
        for (uint32_t tess_index = 0; tess_index < num_tessellations_; ++tess_index) {
            uint32_t faces = prc_api_get_number_faces(owner_->raw(), data_, tess_index);
            tessellations_[tess_index].num_faces = faces;
            tess_faces_storage_.emplace_back(faces);
            tessellations_[tess_index].tess_faces = faces ? tess_faces_storage_.back().data() : nullptr;

            prc_api_tess temp_line_tess{};
            std::vector<prc_api_face> temp_line_faces;
            prc_api_tess* line_ptr = nullptr;
            if (num_line_tessellations_ > 0) {
                temp_line_tess.num_faces = faces;
                temp_line_faces.resize(faces);
                temp_line_tess.tess_faces = faces ? temp_line_faces.data() : nullptr;
                line_ptr = &temp_line_tess;
            }

            uint8_t has_line = 0;
            int code = prc_api_initialize_tessellation(owner_->raw(), data_, model_tree_, tess_index, &tessellations_[tess_index], line_ptr, &has_line);
            if (code != 0) {
                throw std::runtime_error("prc_api_initialize_tessellation failed");
            }

            if (has_line) {
                if (line_tess_index >= num_line_tessellations_) {
                    throw std::runtime_error("Unexpected line tessellation count mismatch");
                }
                line_tess_map_[tess_index] = static_cast<int32_t>(line_tess_index);
                line_tessellations_[line_tess_index] = temp_line_tess;
                line_tess_faces_storage_.push_back(std::move(temp_line_faces));
                line_tessellations_[line_tess_index].tess_faces = line_tess_faces_storage_.back().data();

                for (uint32_t face_index = 0; face_index < faces; ++face_index) {
                    code = prc_api_get_line_tessellation_vertices(owner_->raw(), data_, tess_index, face_index,
                        &line_tessellations_[line_tess_index].tess_faces[face_index], &line_tessellations_[line_tess_index]);
                    if (code != 0) {
                        throw std::runtime_error("prc_api_get_line_tessellation_vertices failed");
                    }
                }

                ++line_tess_index;
            }

            if (tessellations_[tess_index].type == PRC_API_TESS_3D_Wire || tessellations_[tess_index].type == PRC_API_TESS_MarkUp) {
                code = prc_api_get_tessellation_vertices(owner_->raw(), data_, tess_index, 0, nullptr, &tessellations_[tess_index]);
                if (code != 0) {
                    throw std::runtime_error("prc_api_get_tessellation_vertices failed");
                }
            } else {
                for (uint32_t face_index = 0; face_index < faces; ++face_index) {
                    code = prc_api_get_tessellation_vertices(owner_->raw(), data_, tess_index, face_index,
                        &tessellations_[tess_index].tess_faces[face_index], &tessellations_[tess_index]);
                    if (code != 0) {
                        throw std::runtime_error("prc_api_get_tessellation_vertices failed");
                    }
                }
            }
        }

        exact_geom_shells_storage_.assign(num_exact_geom_tessellations_, {});
        exact_geom_faces_storage_.assign(num_exact_geom_tessellations_, {});
        exact_geom_merged_vertices_storage_.assign(num_exact_geom_tessellations_, {});
        exact_geom_tess_counter_ = 0;

        for (uint32_t exact_tess_index = 0; exact_tess_index < num_exact_geom_tessellations_; ++exact_tess_index) {
            uint32_t storage_index = exact_geom_offset_ + exact_tess_index;
            prc_api_tess& obj_tess = tessellations_[storage_index];
            uint32_t shell_count = prc_api_get_number_exact_geom_shells(owner_->raw(), data_, exact_tess_index);

            exact_geom_shells_storage_[exact_tess_index].resize(shell_count);
            exact_geom_faces_storage_[exact_tess_index].resize(shell_count);

            for (uint32_t shell_index = 0; shell_index < shell_count; ++shell_index) {
                uint32_t face_count = prc_api_get_number_exact_geom_faces(owner_->raw(), data_, exact_tess_index, shell_index);
                exact_geom_faces_storage_[exact_tess_index][shell_index].resize(face_count);
                exact_geom_shells_storage_[exact_tess_index][shell_index].num_faces = face_count;
                exact_geom_shells_storage_[exact_tess_index][shell_index].shell_faces =
                    face_count ? exact_geom_faces_storage_[exact_tess_index][shell_index].data() : nullptr;
            }

            obj_tess.num_shells = shell_count;
            obj_tess.shells = shell_count ? exact_geom_shells_storage_[exact_tess_index].data() : nullptr;

            /* tess_index below is just a running counter across every face of every object,
               mirroring demos/viewer/src/scene.cpp; the API writes into obj_tess regardless of its value */
            for (uint32_t shell_index = 0; shell_index < shell_count; ++shell_index) {
                uint32_t face_count = static_cast<uint32_t>(exact_geom_faces_storage_[exact_tess_index][shell_index].size());
                for (uint32_t face_index = 0; face_index < face_count; ++face_index) {
                    int code = prc_api_get_exact_geometry_tessellation_vertices(
                        owner_->raw(), data_, model_tree_, exact_tess_index, shell_index, face_index,
                        exact_geom_tess_counter_++, &obj_tess);
                    if (code != 0) {
                        throw std::runtime_error("prc_api_get_exact_geometry_tessellation_vertices failed");
                    }
                }
            }

            /* Merge the per-face vertex buffers the call above populated into one flat buffer,
               kept in our own storage (never handed to prc_api_release_data) so exact_geometry_*
               accessors below can stay simple; obj_tess.tess_vertices itself is intentionally left
               untouched/null since prc_api_release_exact_geometry_tessellation would try to free it */
            std::vector<prc_api_vertex>& merged = exact_geom_merged_vertices_storage_[exact_tess_index];
            size_t total_vertices = 0;
            for (auto& shell_faces : exact_geom_faces_storage_[exact_tess_index]) {
                for (auto& face : shell_faces) {
                    total_vertices += face.face_vertices.num_vertices;
                }
            }
            merged.resize(total_vertices);
            size_t write_offset = 0;
            for (auto& shell_faces : exact_geom_faces_storage_[exact_tess_index]) {
                for (auto& face : shell_faces) {
                    if (face.face_vertices.num_vertices > 0 && face.face_vertices.vertices != nullptr) {
                        std::memcpy(&merged[write_offset], face.face_vertices.vertices,
                            face.face_vertices.num_vertices * sizeof(prc_api_vertex));
                        write_offset += face.face_vertices.num_vertices;
                    }
                }
            }
        }

        tessellation_initialized_ = true;
    }

    const prc_api_tess& get_tessellation(uint32_t tess_index) const {
        if (tess_index >= num_tessellations_) {
            throw std::out_of_range("Tessellation index out of range");
        }
        return tessellations_[tess_index];
    }

    const prc_api_tess& get_exact_geometry_tessellation(uint32_t exact_tess_index) const {
        if (exact_tess_index >= num_exact_geom_tessellations_) {
            throw std::out_of_range("Exact geometry tessellation index out of range");
        }
        return tessellations_[exact_geom_offset_ + exact_tess_index];
    }

    const std::vector<prc_api_vertex>& get_exact_geometry_merged_vertices(uint32_t exact_tess_index) const {
        if (exact_tess_index >= num_exact_geom_tessellations_) {
            throw std::out_of_range("Exact geometry tessellation index out of range");
        }
        return exact_geom_merged_vertices_storage_[exact_tess_index];
    }

    const prc_api_face& get_face(const prc_api_tess& tess, uint32_t face_index) const {
        if (face_index >= tess.num_faces) {
            throw std::out_of_range("Face index out of range");
        }
        return tess.tess_faces[face_index];
    }

private:
    std::shared_ptr<Context> owner_;
    prc_api_data data_;
    prc_api_product* model_tree_ = nullptr;
    uint32_t num_parts_ = 0;
    uint32_t num_products_ = 0;
    uint32_t num_markups_ = 0;
    std::vector<prc_api_tess> tessellations_;
    std::vector<prc_api_tess> line_tessellations_;
    std::vector<std::vector<prc_api_face>> tess_faces_storage_;
    std::vector<std::vector<prc_api_face>> line_tess_faces_storage_;
    std::vector<int32_t> line_tess_map_;
    std::vector<std::vector<prc_api_shell>> exact_geom_shells_storage_;
    std::vector<std::vector<std::vector<prc_api_face>>> exact_geom_faces_storage_;
    std::vector<std::vector<prc_api_vertex>> exact_geom_merged_vertices_storage_;
    uint32_t exact_geom_tess_counter_ = 0;
    bool exact_geom_only_ = false;
    bool tessellation_initialized_ = false;
    bool scene_walked_ = false;
    uint32_t num_tessellations_ = 0;
    uint32_t num_line_tessellations_ = 0;
    uint32_t num_exact_geom_tessellations_ = 0;
    uint32_t exact_geom_offset_ = 0;
};

/* The node's part and its representation items, as nested dicts:
   name, tess_index (the API's tessellation index, part_detail_index, or None
   when it draws none), tess_file_index, biased_local_coordinate_index,
   local_coordinate_system (16 doubles, column-major, or None),
   behavior_bit_field1/2, is_removed, and items (the same, for each nested
   item). None when the node has no part. Items nest in sets to a depth the
   file chooses, so they are built from an explicit stack. */
py::object ModelNode::part_item_tree() const {
    if (!node_->part) {
        return py::none();
    }
    /* part_detail_index is only set once the tessellations are counted;
       before that every item reads 0 */
    if (owner_) {
        owner_->ensure_tessellations_counted();
    }
    py::dict root;
    std::vector<std::pair<const prc_api_part*, py::dict>> stack;
    stack.emplace_back(node_->part, root);
    while (!stack.empty()) {
        const prc_api_part* item = stack.back().first;
        py::dict d = stack.back().second;
        stack.pop_back();

        d["name"] = lenient_str(item->name);
        if (item->biased_tess_index > 0) {
            d["tess_index"] = item->part_detail_index;
        } else {
            d["tess_index"] = py::none();
        }
        d["tess_file_index"] = item->tess_file_index;
        d["biased_local_coordinate_index"] = item->biased_local_coordinate_index;
        d["local_coordinate_system"] =
            owner_ ? owner_->local_coordinate_system(item->tess_file_index, item->biased_local_coordinate_index)
                   : py::none();
        d["behavior_bit_field1"] = static_cast<uint32_t>(item->behavior_bit_field1);
        d["behavior_bit_field2"] = static_cast<uint32_t>(item->behavior_bit_field2);
        d["is_removed"] = (item->behavior_bit_field2 & 0x20) != 0;
        d["visible"] = item->visible != 0;
        d["item_placement"] = owner_ ? owner_->item_placement(item) : py::none();
        py::list items;
        for (size_t i = 0; i < item->num_rep_items; ++i) {
            py::dict child;
            items.append(child);
            stack.emplace_back(&item->rep_items[i], child);
        }
        d["items"] = items;
    }
    return std::move(root);
}

std::shared_ptr<Document> context_open(const std::shared_ptr<Context>& ctx, const std::string& infile) {
    if (!ctx || !ctx->raw()) {
        throw std::runtime_error("Context is not initialized");
    }

    prc_api_data data = prc_api_open_contents(ctx->raw(), infile.c_str());
    if (!data) {
        throw std::runtime_error("prc_api_open_contents failed");
    }

    return std::make_shared<Document>(ctx, data);
}

} // namespace

std::shared_ptr<Document> context_open_buffer(const std::shared_ptr<Context> &ctx, const py::buffer &buffer) {
    if (!ctx || !ctx->raw()) {
        throw std::runtime_error("Context is not initialized");
    }

    py::buffer_info info = buffer.request();
    if (info.ndim != 1 || info.itemsize != 1) {
        throw std::invalid_argument("open_buffer expects a 1D byte-like buffer (bytes, bytearray, memoryview, or uint8 array)");
    }
    if (!info.ptr || info.size <= 0) {
        throw std::invalid_argument("open_buffer expects a non-empty buffer");
    }

    prc_api_data data = prc_api_open_buffer(
        ctx->raw(),
        static_cast<const uint8_t *>(info.ptr),
        static_cast<size_t>(info.size));
    if (!data) {
        throw std::runtime_error("prc_api_open_buffer failed");
    }

    return std::make_shared<Document>(ctx, data);
}

PYBIND11_MODULE(_core, m) {
    m.doc() = "Initial nanoPRC Python bindings";

    m.def("get_version", &prc_api_get_version, "Return the nanoPRC library version string.");
    m.def("quality_from_string", &quality_from_string_py, py::arg("name"),
        "Parse 'fast', 'medium', or 'exact' into a Quality enum value.");
    m.def("pdf_view_from_bounds", &pdf_view_from_bounds_py,
        py::arg("min"), py::arg("max"),
        "Compute a default camera view dict from a bounding box (min, max).");

    py::enum_<prc_api_scene_item_kind_t>(m, "SceneItemKind")
        .value("PART", PRC_API_SCENE_ITEM_PART)
        .value("EXTRA_WIRE", PRC_API_SCENE_ITEM_EXTRA_WIRE)
        .value("MARKUP", PRC_API_SCENE_ITEM_MARKUP)
        .export_values();

    py::enum_<prc_api_write_texture_format>(m, "WriteTextureFormat")
        .value("RGB", PRC_API_WRITE_TEXTURE_RGB)
        .value("RGBA", PRC_API_WRITE_TEXTURE_RGBA)
        .value("PNG", PRC_API_WRITE_TEXTURE_PNG)
        .value("JPEG", PRC_API_WRITE_TEXTURE_JPEG)
        .export_values();

    py::enum_<prc_api_write_texture_function>(m, "WriteTextureFunction")
        .value("MODULATE", PRC_API_WRITE_TEXTURE_MODULATE)
        .value("REPLACE", PRC_API_WRITE_TEXTURE_REPLACE)
        .export_values();

    py::enum_<prc_api_write_texture_wrap>(m, "WriteTextureWrap")
        .value("REPEAT", PRC_API_WRITE_TEXTURE_WRAP_REPEAT)
        .value("CLAMP_TO_BORDER", PRC_API_WRITE_TEXTURE_WRAP_CLAMP_TO_BORDER)
        .export_values();

    py::enum_<prc_api_write_texture_kind>(m, "WriteTextureKind")
        .value("DIFFUSE", PRC_API_WRITE_TEXTURE_KIND_DIFFUSE)
        .value("OPACITY", PRC_API_WRITE_TEXTURE_KIND_OPACITY)
        .value("SPHERICAL_REFLECTION", PRC_API_WRITE_TEXTURE_KIND_SPHERICAL_REFLECTION)
        .export_values();

    py::enum_<prc_api_quality>(m, "Quality")
        .value("FAST", PRC_API_QUALITY_FAST)
        .value("MEDIUM", PRC_API_QUALITY_MEDIUM)
        .value("EXACT", PRC_API_QUALITY_EXACT)
        .export_values();

    py::enum_<prc_api_pdf_match_kind_t>(m, "PdfMatchKind")
        .value("NONE", PRC_API_PDF_MATCH_NONE)
        .value("PRODUCT", PRC_API_PDF_MATCH_PRODUCT)
        .value("PART", PRC_API_PDF_MATCH_PART)
        .value("MARKUP", PRC_API_PDF_MATCH_MARKUP)
        .export_values();

    py::enum_<prc_api_texture_kind>(m, "TextureKind")
        .value("DIFFUSE", PRC_API_TEXTURE_KIND_DIFFUSE)
        .value("OPACITY", PRC_API_TEXTURE_KIND_OPACITY)
        .value("SPHERICAL_REFLECTION", PRC_API_TEXTURE_KIND_SPHERICAL_REFLECTION)
        .value("OTHER", PRC_API_TEXTURE_KIND_OTHER)
        .export_values();

    py::enum_<prc_api_text_block_mode_t>(m, "TextBlockMode")
        .value("NO_MODE", PRC_API_TEXT_NO_MODE)
        .value("FACE_VIEW_MODE", PRC_API_TEXT_FACE_VIEW_MODE)
        .value("FRAME_DRAW_MODE", PRC_API_TEXT_FRAME_DRAW_MODE)
        .value("FIXED_SIZE_MODE", PRC_API_TEXT_FIXED_SIZE_MODE)
        .export_values();

    py::enum_<prc_api_write_markup_block_t>(m, "WriteMarkupBlock")
        .value("NO_BLOCK", PRC_API_WRITE_MARKUP_NO_BLOCK)
        .value("FACE_VIEW", PRC_API_WRITE_MARKUP_FACE_VIEW)
        .value("FRAME_DRAW", PRC_API_WRITE_MARKUP_FRAME_DRAW)
        .value("FIXED_SIZE", PRC_API_WRITE_MARKUP_FIXED_SIZE)
        .export_values();

    py::enum_<prc_api_write_markup_element_kind_t>(m, "WriteMarkupElementKind")
        .value("STROKE", PRC_API_WRITE_MARKUP_STROKE)
        .value("TRIANGLES", PRC_API_WRITE_MARKUP_TRIANGLES)
        .value("TEXT", PRC_API_WRITE_MARKUP_TEXT)
        .export_values();

    py::enum_<prc_api_write_markup_behavior_t>(m, "WriteMarkupBehavior", py::arithmetic())
        .value("HIDDEN", PRC_API_WRITE_MARKUP_BEHAVIOR_HIDDEN)
        .value("HAS_FRAME", PRC_API_WRITE_MARKUP_BEHAVIOR_HAS_FRAME)
        .value("NOT_MODIFIABLE", PRC_API_WRITE_MARKUP_BEHAVIOR_NOT_MODIFIABLE)
        .value("ZOOMABLE", PRC_API_WRITE_MARKUP_BEHAVIOR_ZOOMABLE)
        .value("ON_TOP", PRC_API_WRITE_MARKUP_BEHAVIOR_ON_TOP)
        .value("FLIPABLE", PRC_API_WRITE_MARKUP_BEHAVIOR_FLIPABLE)
        .export_values();

    py::enum_<prc_api_write_markup_type_t>(m, "WriteMarkupType")
        .value("UNKNOWN", PRC_API_WRITE_MARKUP_TYPE_UNKNOWN)
        .value("TEXT", PRC_API_WRITE_MARKUP_TYPE_TEXT)
        .value("DIMENSION", PRC_API_WRITE_MARKUP_TYPE_DIMENSION)
        .value("ARROW", PRC_API_WRITE_MARKUP_TYPE_ARROW)
        .value("BALLOON", PRC_API_WRITE_MARKUP_TYPE_BALLOON)
        .value("CIRCLE_CENTER", PRC_API_WRITE_MARKUP_TYPE_CIRCLE_CENTER)
        .value("COORDINATE", PRC_API_WRITE_MARKUP_TYPE_COORDINATE)
        .value("DATUM", PRC_API_WRITE_MARKUP_TYPE_DATUM)
        .value("FASTENER", PRC_API_WRITE_MARKUP_TYPE_FASTENER)
        .value("GDT", PRC_API_WRITE_MARKUP_TYPE_GDT)
        .value("LOCATOR", PRC_API_WRITE_MARKUP_TYPE_LOCATOR)
        .value("MEASUREMENT_POINT", PRC_API_WRITE_MARKUP_TYPE_MEASUREMENT_POINT)
        .value("ROUGHNESS", PRC_API_WRITE_MARKUP_TYPE_ROUGHNESS)
        .value("WELDING", PRC_API_WRITE_MARKUP_TYPE_WELDING)
        .value("TABLE", PRC_API_WRITE_MARKUP_TYPE_TABLE)
        .value("OTHER", PRC_API_WRITE_MARKUP_TYPE_OTHER)
        .export_values();

    // --------------------------------------------------------

    m.attr("PRC_API_ERROR_MEMORY") = py::int_(PRC_API_ERROR_MEMORY);
    m.attr("PRC_API_ERROR_PARAMETER") = py::int_(PRC_API_ERROR_PARAMETER);
    m.attr("PRC_API_ERROR_PARSER") = py::int_(PRC_API_ERROR_PARSER);
    m.attr("PRC_API_ERROR_UNSUPPORTED") = py::int_(PRC_API_ERROR_UNSUPPORTED);
    m.attr("PRC_API_WRITE_RI_SURFACE") = py::int_(static_cast<int>(PRC_API_WRITE_RI_SURFACE));
    m.attr("PRC_API_WRITE_RI_WIRE") = py::int_(static_cast<int>(PRC_API_WRITE_RI_WIRE));
    m.attr("PRC_API_WRITE_TESS_KIND_TRIANGLES") = py::int_(static_cast<int>(PRC_API_WRITE_TESS_KIND_TRIANGLES));
    m.attr("PRC_API_WRITE_TESS_KIND_WIRE") = py::int_(static_cast<int>(PRC_API_WRITE_TESS_KIND_WIRE));
    m.attr("PRC_API_WRITE_TESS_KIND_COMPRESSED") = py::int_(static_cast<int>(PRC_API_WRITE_TESS_KIND_COMPRESSED));
    m.attr("PRC_API_TESS_UNKNOWN") = py::int_(static_cast<int>(PRC_API_TESS_UNKNOWN));
    m.attr("PRC_API_TESS_3D") = py::int_(static_cast<int>(PRC_API_TESS_3D));
    m.attr("PRC_API_TESS_3D_Compressed") = py::int_(static_cast<int>(PRC_API_TESS_3D_Compressed));
    m.attr("PRC_API_TESS_3D_Wire") = py::int_(static_cast<int>(PRC_API_TESS_3D_Wire));
    m.attr("PRC_API_TESS_3D_Wire_Extra") = py::int_(static_cast<int>(PRC_API_TESS_3D_Wire_Extra));
    m.attr("PRC_API_TESS_MarkUp") = py::int_(static_cast<int>(PRC_API_TESS_MarkUp));
    m.attr("PRC_API_EXACT_GEOM") = py::int_(static_cast<int>(PRC_API_EXACT_GEOM));
    m.attr("PRC_API_WRITE_TESS_KIND_MARKUP") = py::int_(static_cast<int>(PRC_API_WRITE_TESS_KIND_MARKUP));

    py::class_<Context, std::shared_ptr<Context>>(m, "Context")
        .def(py::init<>())
        .def("open", &context_open, py::arg("infile"), "Open PRC/PDF contents")
        .def("open_buffer", &context_open_buffer, py::arg("data"),
            "Open PRC/PDF contents from a bytes, bytearray, or memoryview buffer")
        .def("print_error_stack", &Context::print_error_stack,
            "Print current nanoPRC error stack to stdout")
        // --- [NEW IN BATCH 1: Context properties & methods] ---
        .def_property("exact_geom_quality", &Context::get_exact_geom_quality, &Context::set_exact_geom_quality,
            "Exact geometry tessellation quality level (FAST, MEDIUM, or EXACT).")
        .def("decode_pdf_node_path", &decode_pdf_node_path_py, py::arg("pdf_n_str"),
            "Decode a PDF /3DNode /N string into node_path and parent_path dicts.")
        // ------------------------------------------------------
        .def("write_prc_file", &context_write_prc_file,
            py::arg("filename"), py::arg("model_name"), py::arg("root"), py::arg("tess_entries"),
            "Write a PRC file using write-node/tessellation dictionaries.")
        .def("write_prc_buffer", &context_write_prc_buffer,
            py::arg("model_name"), py::arg("root"), py::arg("tess_entries"),
            "Encode PRC bytes in memory and return them as Python bytes.")
        .def("pdf_embed_prc", &context_pdf_embed_prc,
            py::arg("pdf_path"), py::arg("prc_bytes"), py::arg("options") = py::none(),
            "Embed PRC bytes into a single-page 3D PDF file.")
        .def("mesh_has_nonmanifold_fans", &context_mesh_has_nonmanifold_fans,
            py::arg("positions"), py::arg("tri_indices"),
            py::arg("tol_mode") = "relative", py::arg("tol_value") = 1e-6,
            "Return True if any vertex is touched by multiple disconnected triangle fans.")
        .def("write_bounds", &context_write_bounds,
            py::arg("root"), py::arg("tess_entries"),
            "Return ((min_x, min_y, min_z), (max_x, max_y, max_z)) for the write tree, or None if empty.")
        .def("mesh_weld_and_split", &context_mesh_weld_and_split,
            py::arg("positions"), py::arg("tri_indices"),
            py::arg("tol_mode") = "relative", py::arg("tol_value") = 1e-6,
            "Weld coincident vertices, split non-manifold fan vertices, and return (positions, tri_indices).");

    py::class_<PySceneInstance>(m, "SceneInstance")
        .def_readonly("kind", &PySceneInstance::kind)
        .def_readonly("name", &PySceneInstance::name)
        .def_readonly("product_name", &PySceneInstance::product_name)
        .def_readonly("part_name", &PySceneInstance::part_name)
        .def_readonly("markup_name", &PySceneInstance::markup_name)
        .def_readonly("tess_type", &PySceneInstance::tess_type)
        .def_readonly("visible", &PySceneInstance::visible)
        .def_readonly("is_removed", &PySceneInstance::is_removed)
        .def_readonly("has_bounds", &PySceneInstance::has_bounds)
        .def_property_readonly("bounds", &PySceneInstance::bounds_tuple,
            "World-space ((min_x, min_y, min_z), (max_x, max_y, max_z)) bounding box.")
        .def_property_readonly("transform", &PySceneInstance::transform_matrix,
            "Accumulated 4x4 float64 world transformation matrix.")
        .def_readonly("positions", &PySceneInstance::positions,
            "(N, 3) float32 local vertex positions.")
        .def_readonly("normals", &PySceneInstance::normals,
            "(N, 3) float32 local vertex normals.")
        .def_readonly("colors", &PySceneInstance::colors,
            "(N, 4) float32 vertex RGBA colors.")
        .def_readonly("uvs", &PySceneInstance::uvs,
            "(N, 2) float32 vertex UV coordinates.")
        .def_readonly("primitives", &PySceneInstance::primitives,
            "List of {face_index, type, indices} primitive dicts.")
        .def_readonly("face_materials", &PySceneInstance::face_materials,
            "List of {face_index, is_material, has_transparency, material} dicts.")
        .def_readonly("node_path", &PySceneInstance::node_path)
        .def_readonly("parent_product_path", &PySceneInstance::parent_product_path)
        .def("__repr__", &PySceneInstance::repr);

    py::class_<View>(m, "View")
        .def_property_readonly("name", &View::name)
        .def_property_readonly("matrix", &View::matrix)
        .def_property_readonly("camera_z", &View::camera_z);

    py::class_<ModelNode, std::shared_ptr<ModelNode>>(m, "ModelNode")
        .def_property_readonly("name", &ModelNode::name)
        .def_property_readonly("is_model", &ModelNode::is_model)
        .def_property_readonly("node_type", &ModelNode::node_type)
        .def_property_readonly("num_children", &ModelNode::num_children)
        .def_property_readonly("num_markups", &ModelNode::num_markups)
        .def_property_readonly("has_part", &ModelNode::has_part)
        .def_property_readonly("part_name", &ModelNode::part_name)
        .def_property_readonly("part_name_same_as_product", &ModelNode::part_name_same_as_product)
        .def("attributes", &ModelNode::attributes,
            "Return model-node attributes as a list of {base_title, entries[]} dictionaries.")
        .def("part_attributes", &ModelNode::part_attributes,
            "Return part attributes as a list of {base_title, entries[]} dictionaries.")
        .def_property_readonly("location", &ModelNode::location,
            "This node's placement relative to its parent: 16 doubles, column-major, or None for none.")
        .def_property_readonly("behavior_bit_field1", &ModelNode::behavior_bit_field1)
        .def_property_readonly("behavior_bit_field2", &ModelNode::behavior_bit_field2)
        .def_property_readonly("is_removed", &ModelNode::is_removed,
            "True when the product is marked removed (PRC_GRAPHICS_Removed); Adobe Acrobat draws "
            "neither it nor anything under it.")
        // --- [NEW IN BATCH 1: ModelNode visible property] ---
        .def_property_readonly("visible", &ModelNode::visible,
            "True when the node is visible by default after resolving hierarchy inheritance.")
        // ----------------------------------------------------
        .def("part_item_tree", &ModelNode::part_item_tree,
            "Return the node's part and its representation items as nested dicts (name, tess_index, "
            "tess_file_index, biased_local_coordinate_index, local_coordinate_system, item_placement, "
            "behavior_bit_field1/2, is_removed, visible, items), or None when it has no part.")
        .def("children", &ModelNode::children)
        .def("__repr__", &ModelNode::repr);

        py::class_<Document, std::shared_ptr<Document>>(m, "Document")
            .def_property_readonly("is_open", &Document::is_open)
            // --- [NEW IN BATCH 1: Document properties & methods] ---
            .def_property_readonly("written_by_nanoprc", &Document::written_by_nanoprc,
                "True if the opened PRC header identifies nanoPRC as the producer.")
            .def("find_node_by_pdf_name", &Document::find_node_by_pdf_name, py::arg("pdf_n_str"),
                "Resolve a PDF 3DView /NA /N string to a matching product, part, or markup.")
            // -------------------------------------------------------
            .def_property_readonly("number_of_views", &Document::number_of_views)
            .def("get_view", &Document::get_view, py::arg("view_index"), "Return metadata for a named view.")
            .def("local_coordinate_system", &Document::local_coordinate_system,
                py::arg("file_index"), py::arg("biased_index"),
                "Return the matrix of a part's or representation item's local coordinate system "
                "(its tess_file_index and biased_local_coordinate_index): 16 doubles, column-major, or None.")
            .def("prepare_model_tree", &Document::prepare_model_tree,
                "Compute model tree counts required before tree creation.")
            .def("has_model_tree", &Document::has_model_tree,
                "Return whether a model tree has already been created.")
            .def("create_model_tree", &Document::create_model_tree,
                "Create the model tree and return its root node.")
            .def_property("exact_geom_only", &Document::exact_geom_only, &Document::set_exact_geom_only,
                "If True, tessellation is always rebuilt from exact geometry, even for RIs that also "
                "have stored tessellation data. A part that has only a stored tessellation is left out."
                "Must be set before tessellations are accessed.")
            .def("tessellation_counts", &Document::tessellation_counts,
                "Return a tuple (num_tess, num_line_tess) after the model tree exists.")
            .def("exact_geometry_tessellation_count", &Document::exact_geometry_tessellation_count,
                "Return the number of exact-geometry tessellations.")
            .def("number_of_faces", &Document::number_of_faces, py::arg("tess_index"),
                "Return the number of faces in a tessellation. For a PRC_API_TESS_3D_Compressed "
                "tessellation every face gives the whole mesh, so walk face 0 alone.")
            .def("tessellation_vertex_count", &Document::tessellation_vertex_count, py::arg("tess_index"),
                "Return the number of vertices in the tessellation vertex buffer.")
            .def("tessellation_vertex_positions", &Document::tessellation_vertex_positions, py::arg("tess_index"),
                "Return a zero-copy (n,3) float array of tessellation vertex positions.")
            .def("tessellation_vertex_normals", &Document::tessellation_vertex_normals, py::arg("tess_index"),
                "Return a zero-copy (n,3) float array of tessellation vertex normals.")
            .def("tessellation_vertex_colors", &Document::tessellation_vertex_colors, py::arg("tess_index"),
                "Return a zero-copy (n,4) float array of tessellation vertex colors.")
            .def("tessellation_vertex_uvs", &Document::tessellation_vertex_uvs, py::arg("tess_index"),
                "Return a zero-copy (n,2) float array of tessellation vertex UV coordinates.")
            .def("tessellation_info", &Document::tessellation_info, py::arg("tess_index"),
                "Return metadata for one tessellation (name, type and source indices).")
            .def("exact_geometry_tessellation_info", &Document::exact_geometry_tessellation_info, py::arg("exact_tess_index"),
                "Return metadata for one exact-geometry tessellation.")
            .def("exact_geometry_vertex_count", &Document::exact_geometry_vertex_count, py::arg("exact_tess_index"),
                "Return the number of vertices in one exact-geometry tessellation.")
            .def("exact_geometry_vertex_positions", &Document::exact_geometry_vertex_positions, py::arg("exact_tess_index"),
                "Return a zero-copy (n,3) float array of exact-geometry vertex positions.")
            .def("face_vertex_count", &Document::face_vertex_count,
                py::arg("tess_index"), py::arg("face_index"),
                "Return the number of vertices in a tessellation face.")
            .def("face_vertex_positions", &Document::face_vertex_positions,
                py::arg("tess_index"), py::arg("face_index"),
                "Return a zero-copy (m,3) float array of face vertex positions.")
            .def("face_vertex_normals", &Document::face_vertex_normals,
                py::arg("tess_index"), py::arg("face_index"),
                "Return a zero-copy (m,3) float array of face vertex normals.")
            .def("face_vertices", &Document::face_vertices,
                py::arg("tess_index"), py::arg("face_index"),
                "Return a list of vertex positions for a tessellation face.")
            .def("face_material", &Document::face_material,
                py::arg("tess_index"), py::arg("face_index"),
                "Return material and style metadata for a tessellation face.")
            .def("face_graphics_primitive_count", &Document::face_graphics_primitive_count,
                py::arg("tess_index"), py::arg("face_index"),
                "Return the number of graphics primitives for a tessellation face.")
            .def("get_graphics_primitive", &Document::get_graphics_primitive,
                py::arg("tess_index"), py::arg("face_index"), py::arg("primitive_index"),
                "Return a graphics primitive descriptor with index buffer.")
            .def("number_of_text_primitives", &Document::number_of_text_primitives,
                py::arg("tess_index"),
                "Return the number of text primitives for a tessellation.")
            .def("get_texture_layers", &Document::get_texture_layers,
                py::arg("tess_index"), py::arg("face_index"),
                "Return a list of subsequent texture layers chained after a face's primary texture.")
            .def("get_markup_line_block", &Document::get_markup_line_block,
                py::arg("tess_index"), py::arg("line_index"),
                "Return the markup block mode and origin for one line primitive of a markup tessellation.")
            .def("get_text_primitive", &Document::get_text_primitive,
                py::arg("tess_index"), py::arg("text_index"),
                "Return text primitive metadata for a tessellation.")
            .def("walk_scene", &Document::walk_scene,
                py::arg("include_hidden") = false,
                py::arg("include_extra_wires") = false,
                py::arg("include_markups") = false,
                py::arg("exact_geom_only") = false,
                "Traverse the scene via prc_api_walk_scene and return (instances, scene_bounds).");
}