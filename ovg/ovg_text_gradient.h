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
    bool prefer_atlas_alpha{}; // Private opt-in; otherwise use the O3 mesh as before.
};

struct ovg_text_gradient_stats {
    size_t gradient_glyphs{}, fallback_glyphs{}; // Failed eligible glyphs, not untouched color glyphs.
    bool shaped{}; // Shape-cache miss for this call.
    size_t budget_failures{}, mesh_failures{}, publication_failures{};
    size_t atlas_glyphs{};
};
struct ovg_text_gradient_test_options {
    ovg_text_gradient_stats* stats{};
    unsigned glyph_limit{}; // Zero uses the hard limit; nonzero can only lower it.
    bool fail_publish{};
    unsigned frame_glyph_limit{};
    size_t glyph_vertex_limit{};
    bool split_atlas_batches{}; // Pixel oracle: submit one mask glyph per draw.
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
// A Vulkan submission/cancellation error requiring a device rebuild is not
// a recoverable atlas retry; callers must rebuild the GPU device.
// Explicit O2 opt-in is separate from O3 eligibility.
// Optional test sink counts actual mask draws/indices recorded by the backend,
// not prepared glyphs. Use the counts only when the frame submits successfully.
struct ovg_text_atlas_draw_counts {
    size_t draws{}, indices{};
};
struct SDL_GPUTexture;
struct ovg_text_atlas_upload_counts {
    size_t full_copies{}, partial_copies{}, bytes{}; // Encoded logical texel bytes, not staging capacity.
    bool previous_frame_in_flight{}; // Queried after encoding copies, before the main pass.
    SDL_GPUTexture* first_partial_texture{}; // Borrowed until its renderer or resident page is retired.
    size_t quarantined_staging_slots{}; // VGUI only, after a fatal error.
};
struct ovg_text_atlas_test_options {
    ovg_text_atlas_upload_counts* uploads{};
    bool force_full{};           // Full-copy pixel oracle; unchanged pages still skip.
    bool cancel_after_uploads{}; // Cancel before the main pass, after copy commands have been encoded.
    bool submit_copies_only{};   // Submit with a real fence but don't start the main pass.
    bool simulate_failed_cancel{}; // With cancel_after_uploads: cancel safely, then exercise device quarantine.
};
bool ovg_text_gradient_render_sdl3(rvg_t*, vg_fbo_t*, bool srgb_byte_blend,
    void(*draw)(void*, rvg_t*), void* user, bool enable_colr = false, ovg_text_atlas_draw_counts* = nullptr,
    const ovg_text_atlas_test_options* = nullptr);
bool vgpu_text_gradient_render_sdl3(rvg_t*, vg_fbo_t*, bool srgb_byte_blend,
    void(*draw)(void*, rvg_t*), void* user, bool enable_colr = false, ovg_text_atlas_draw_counts* = nullptr,
    const ovg_text_atlas_test_options* = nullptr);

// Opt-in O3 benchmark instrumentation, not an installed API. Counts primary
// render-pass draws (not effect passes); the benchmark supplies only text.
// Bytes are logical payloads or the specified CPU scratch capacities, not
// allocator/driver residency. Uniform bytes count pushes in main render passes.
// Timings are host elapsed time, not GPU time.
struct ovg_text_gradient_frame_metrics {
    double encode_us{}, submit_host_us{};
    size_t shape_misses{}, gradient_arena_peak_bytes{}, gradient_mesh_capacity_peak_bytes{};
    size_t raster_batch_capacity_bytes{};
    size_t primary_draws{}, gradient_draws{}, atlas_draws{}, atlas_indices{};
    size_t vertex_payload_bytes{}, index_payload_bytes{};
    size_t vertex_uniform_bytes{}, fragment_uniform_bytes{}, geometry_pipeline_creations{};
    size_t gpu_atlas_nominal_bytes{}, atlas_upload_bytes{};
};
bool vgpu_text_gradient_render_sdl3_measured(rvg_t*, vg_fbo_t*, bool srgb_byte_blend,
    void(*draw)(void*, rvg_t*), void* user, ovg_text_gradient_frame_metrics&);

// Internal renderer-to-encoder bridge. Neither target nor frame pointers may escape.
bool ovg_encode_text_gradient_frame(rvg_t*, vg_fbo_t*, bool eligible, bool colr_eligible,
    void(*draw)(void*, rvg_t*), bool(*consume)(void*, ovg_draw_data_t&), void* user);
bool ovg_encode_text_gradient_frame_measured(rvg_t*, vg_fbo_t*, bool eligible,
    void(*draw)(void*, rvg_t*), bool(*consume)(void*, ovg_draw_data_t&), void* user,
    ovg_text_gradient_frame_metrics&);

// Private upload descriptors carry a full atlas page plus its stable lifetime
// and content revision. A renderer must not key this cache by legacy image id.
inline constexpr uint32_t ovg_scoped_atlas_tag = UINT32_MAX - 1;
namespace ovg { class atlas_page_changes; }
struct ovg_scoped_atlas {
    std::weak_ptr<ovg_image_data> owner;
    uint64_t revision;
    const ovg::atlas_page_changes* changes; // Borrowed only during the synchronous consumer callback.
    bool raster_scoped; // Ordinary geometry selected a scoped descriptor at encoding time.
};
bool ovg_get_scoped_atlas(rvg_t*, vg_image_t*, ovg_scoped_atlas&);

// Private payload, valid only during the existing synchronous O3 frame.
inline constexpr int ovg_text_atlas_linear = 8;
struct ovg_text_atlas_paint : vg_gradient_t {
    vg_image_t* page{};
};
inline const vg_image_t* ovg_text_atlas_page(const vgcmd_t& cmd) {
    if (!cmd.state || cmd.state->pushConsts.fsq_patternType != ovg_text_atlas_linear) return nullptr;
    const auto* p = cmd.state->pattern;
    if (!p || p->type != VG_PATTERN_TYPE_LINEAR || !p->data) return nullptr;
    const auto* g = static_cast<const vg_gradient_t*>(p->data);
    return g->type == ovg_text_atlas_linear ? static_cast<const ovg_text_atlas_paint*>(g)->page : nullptr;
}

struct glyph_draw_cmd;
bool ovg_is_gray_atlas_glyph(const glyph_draw_cmd&);
