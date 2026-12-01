#pragma once

#include "ovg_colr.h"
#include <harfbuzz/hb.h>
#include <array>
#include <vector>

namespace ovg_colr {

// Exact immutable bytes are checked before looking at the supported paint
// subset. Profiles describe independently known layers, not the HB result.
enum class profile { none, layers, gradient, wide, pixel_opaque, pixel_alpha, pixel_transparent };
profile approve(hb_font_t*, uint32_t gid, const ovg_colr_test_options*);

struct outline_command {
    enum kind { move, line, quad, close } op;
    glm::dvec2 point{}, control{};
};
struct layer {
    uint32_t gid = 0, rgba = 0;
    glm::dmat3 outline{1}, paint{1};
    std::vector<outline_command> path;
    std::array<glm::dvec2, 3> anchors{};
    std::array<hb_color_stop_t, MAX_STOPS> stops{};
    unsigned stop_count = 0;
};
struct paint_graph {
    std::vector<layer> layers;
    ovg_colr_result result = ovg_colr_result::none;
};
paint_graph collect(hb_font_t*, uint32_t gid, profile, const ovg_colr_test_options*);

double cross(glm::dvec2 a, glm::dvec2 b);
bool invertible(const glm::dmat3&);

} // namespace ovg_colr
