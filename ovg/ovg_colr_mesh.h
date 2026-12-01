#pragma once

#include "ovg_colr_collect.h"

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

} // namespace ovg_colr
