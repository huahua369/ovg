#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>
#include <glm/glm.hpp>
#include "ovg_c.h"

// Internal descriptor tag for immutable COLR fallback tiles, not a texture layer.
inline constexpr uint32_t ovg_color_tile_tag = UINT32_MAX;
inline constexpr int ovg_color_tile_side = 512;
// These quads replace outline draws and must honor the vector clip mask.
inline constexpr uint8_t ovg_color_tile_clip = 0x80;

struct ovg_color_tile_budget {
	size_t cpu_limit = 4u * 1024 * 1024;
	size_t gpu_limit = 4u * 1024 * 1024;
	std::atomic_size_t cpu_bytes{0}, gpu_bytes{0};
	std::atomic_size_t rejected{0}, raster_failures{0}, upload_failures{0};
	std::atomic_size_t gpu_budget_misses{0};

	static bool reserve(std::atomic_size_t& used, size_t limit, size_t bytes) {
		auto current = used.load();
		do {
			if (current > limit || bytes > limit - current) return false;
		} while (!used.compare_exchange_weak(current, current + bytes));
		return true;
	}
};

// Each glyph uses an immutable one-entry page. Neither atlas eviction nor a
// reset can change the pixels of a page referenced by an outstanding frame.
struct ovg_color_tile : vg_image_t {
	std::shared_ptr<ovg_color_tile_budget> budget;
	std::vector<uint32_t> pixels; // Premultiplied BGRA, including the sampling border.
	int x = 0, y = 0, raster_size = 0;

	~ovg_color_tile() {
		if (budget) budget->cpu_bytes -= pixels.size() * sizeof(uint32_t);
	}
};

// Only live tiles created by OVG are registered; an application-supplied
// texture array layer is never interpreted as a derived C++ object.
std::shared_ptr<ovg_color_tile> ovg_new_color_tile();
std::shared_ptr<ovg_color_tile> ovg_find_color_tile(vg_image_t* image);
