#pragma once

// Private, trusted offscreen experiment. Not installed; no renderer/ABI opt-in by default.
#include <glm/glm.hpp>
#include "ovg_c.h"
#include <span>

// The test authorization never bypasses collector or frame validation.
enum class ovg_colr_result {
    none, published, unsupported, stops, limit, clip, gradient, signature, outline, tessellation, reservation
};
enum class ovg_colr_pixel_fixture { none, opaque, alpha, transparent };
struct ovg_colr_test_options {
    std::span<const unsigned char> exact_font;
    uint32_t gid = 0;
    bool expect_wide = false;
    unsigned fill_limit = 16;
    unsigned path_limit = 4096;
    unsigned fail_tess_layer = 0; // 1-based; zero disables injection.
    bool fail_reservation = false;
    bool fail_callback_creation = false;
    bool fail_atlas_upload = false;
    ovg_colr_result* result = nullptr;
    unsigned* collected_layers = nullptr;
    ovg_colr_pixel_fixture pixel_fixture = ovg_colr_pixel_fixture::none;
};

// The backend supplies a pinned FBO and consumes commands synchronously.
// The consumer returns true only if the GPU submission succeeds and clears
// descriptor dirty flags only for uploads recorded in that submission.
// Observations and discarded frames acknowledge nothing. Do not retain pointers.
void ovg_colr_encode_frame(rvg_t*, vg_fbo_t*, bool eligible,
    void(*draw)(void*, rvg_t*), bool(*consume)(void*, ovg_draw_data_t&), void* user,
    const ovg_colr_test_options* test = nullptr);
