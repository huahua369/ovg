#pragma once

#include "ovg_colr_collect.h"
#include <cstddef>
#include <span>

namespace ovg_colr {

struct mesh_layer {
    glm::ivec2 vertex, index;
    uint32_t rgba;
    // Stored only on the gradient layer. Vertex UV.x is its unclamped t.
    vg_gradient_t gradient;
};
struct mesh {
    vg_vector<ovgVertex> vertices;
    vg_vector<uint32_t> indices;
    vg_vector<mesh_layer> layers;
    explicit mesh(vg_alloc_cx* ac) : vertices(ac), indices(ac), layers(ac) {}
};

ovg_colr_result prepare_mesh(mesh&, vg_alloc_cx*, const paint_graph&, const glm::dmat3& device_from_font,
    const ovg_colr_test_options*);

struct text_mesh_workspace {
    vg_vector<std::max_align_t> arena;
    explicit text_mesh_workspace(vg_alloc_cx* ac) : arena(ac) {}
};

// The caller verifies a static, ordinary TrueType glyph and the linear PAD brush.
// packed_path is path_builder's already Y-down outline. An empty path succeeds
// without ink. Each call replaces out; on failure out is empty and reusable.
ovg_colr_result prepare_text_gradient_mesh(mesh& out, text_mesh_workspace& workspace,
    std::span<const float> packed_path, const glm::dmat3& device_from_glyph,
    const glm::dvec3& t_from_device, const vg_gradient_t& brush);

// Decode OVG's unpremultiplied sRGB 0xAABBGGRR and premultiply by its
// byte alpha times extra_alpha (already validated in [0,1]).
glm::vec4 linear_premultiplied_stop(uint32_t color, float extra_alpha);

} // namespace ovg_colr
