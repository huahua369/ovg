#pragma once

struct rvg_t;
struct vg_fbo_t;
struct ovg_draw_data_t;
struct ovg_colr_test_options;

// Private single-frame entry points for each backend's own offscreen FBO.
// The entry retains the original offscreen attachments and uses a local FBO
// snapshot through synchronous consumption, even if draw resets or destroys
// the original FBO. Keep the canvas, context and device alive. Do not reenter
// the renderer or use a context with another frame in progress.
// A missing/incomplete target or window/swapchain still records via O1, but
// does not submit. A valid offscreen target can submit O1 even if ineligible.
struct ovg_colr_sdl3_observer {
	// In place of GPU submission, inspect the final commands (including O1
	// with data.fbo == nullptr when unbound). Uses draw's user pointer. Copy
	// values synchronously; none of the frame's pointers may be retained.
	void (*inspect)(void*, const ovg_draw_data_t&) = nullptr;
	const ovg_colr_test_options* options = nullptr;
};

void ovg_colr_render_sdl3(rvg_t*, vg_fbo_t*, bool srgb_byte_blend,
	void (*draw)(void*, rvg_t*), void* user, const ovg_colr_sdl3_observer* observer = nullptr);
void vgpu_colr_render_sdl3(rvg_t*, vg_fbo_t*, bool srgb_byte_blend,
	void (*draw)(void*, rvg_t*), void* user, const ovg_colr_sdl3_observer* observer = nullptr);

// Pre-recording checks; the wrappers apply them to the retained snapshot.
// srgb_byte_blend must describe the caller's actual composition, not the format.
bool ovg_colr_target_eligible(vg_fbo_t*, bool srgb_byte_blend);
bool vgpu_colr_target_eligible(vg_fbo_t*, bool srgb_byte_blend);
