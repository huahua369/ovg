#pragma once

// Private SDL3 experiment; not an installed text-style or callback extension.
#include <glm/glm.hpp>
#include "ovg_c.h"
#include <memory>
#include <span>

struct ovg_text_gradient_stop {
    float offset;
    uint32_t color; // Straight sRGB bytes, 0xAABBGGRR.
};

struct ovg_text_gradient {
    vec2 start, end; // Normalized against the aligned paragraph rectangle.
    std::span<const ovg_text_gradient_stop> stops;
};

struct ovg_text_gradient_stats {
    size_t gradient_glyphs{}, fallback_glyphs{}; // Failed eligible glyphs, not untouched color glyphs.
    bool shaped{}; // Shape-cache miss for this call.
    size_t budget_failures{}, mesh_failures{}, publication_failures{};
};
struct ovg_text_gradient_test_options {
    ovg_text_gradient_stats* stats{};
    unsigned glyph_limit{}; // Zero uses the hard limit; nonzero can only lower it.
    bool fail_publish{};
    unsigned frame_glyph_limit{};
    size_t glyph_vertex_limit{};
};

// Draw on an OVG command canvas (new_ctx_cb). Inputs are borrowed for the call
// only. Outside a compatible target scope this encodes the old solid body.
void ovg_add_text_gradient(rvg_t*, text_st_t*, text_style_t*, text_box_rt*, const ovg_text_gradient*,
    const ovg_text_gradient_test_options* = nullptr);

// Backends retain an actual offscreen target through this synchronous scope.
// Return false without drawing if no usable offscreen target exists; use the
// ordinary canvas/renderer path for e.g. swapchains. A usable but ineligible
// target still submits the frame, without O3. The callback must not reenter a
// renderer or clear the canvas. Keep the canvas, backend context/device alive.
// Explicit O2 opt-in is separate from O3 eligibility.
bool ovg_text_gradient_render_sdl3(rvg_t*, vg_fbo_t*, bool srgb_byte_blend,
    void(*draw)(void*, rvg_t*), void* user, bool enable_colr = false);
bool vgpu_text_gradient_render_sdl3(rvg_t*, vg_fbo_t*, bool srgb_byte_blend,
    void(*draw)(void*, rvg_t*), void* user, bool enable_colr = false);

// Internal renderer-to-encoder bridge. Neither target nor frame pointers may escape.
bool ovg_encode_text_gradient_frame(rvg_t*, vg_fbo_t*, bool eligible, bool colr_eligible,
    void(*draw)(void*, rvg_t*), bool(*consume)(void*, ovg_draw_data_t&), void* user);

// Private upload descriptors carry a full atlas page plus its stable lifetime
// and content revision. A renderer must not key this cache by legacy image id.
inline constexpr uint32_t ovg_scoped_atlas_tag = UINT32_MAX - 1;
struct ovg_scoped_atlas {
    std::weak_ptr<ovg_image_data> owner;
    uint64_t revision;
};
bool ovg_get_scoped_atlas(rvg_t*, vg_image_t*, ovg_scoped_atlas&);
