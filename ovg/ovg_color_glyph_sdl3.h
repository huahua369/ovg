#pragma once

#include "ovg_color_glyph.h"
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_properties.h>
#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <new>
#include <unordered_map>

// Shared SDL3-side cache: OVG's reference renderer and VGUI's lightweight
// renderer have separate contexts, but must charge the same font-cache budget.
class ovg_sdl3_color_tiles {
	struct slot {
		SDL_GPUTextureSamplerBinding binding{};
		std::shared_ptr<ovg_color_tile_budget> budget;
		size_t bytes = 0;
		size_t retry_at_bytes = 0;
		bool failed = false;
		slot* next_encoded = nullptr;

		void drop_handles(SDL_GPUDevice* device) {
			if (binding.sampler) SDL_ReleaseGPUSampler(device, binding.sampler);
			if (binding.texture) SDL_ReleaseGPUTexture(device, binding.texture);
			binding = {};
		}

		void refund() {
			if (budget) budget->gpu_bytes -= bytes;
			budget.reset();
			bytes = 0;
		}

		void release(SDL_GPUDevice* device) {
			drop_handles(device);
			refund();
		}
	};
	using slot_map = std::map<std::weak_ptr<ovg_color_tile>, slot, std::owner_less<>>;
	slot_map slots;
	std::unordered_map<const vg_image_t*, slot*> bindings;
	slot* encoded = nullptr;

	static bool upload(SDL_GPUDevice* device, SDL_GPUCommandBuffer* cmd, slot& out,
		const ovg_color_tile& tile, int width, int height, bool& texture_created) {
		SDL_GPUTextureCreateInfo texture{};
		texture.type = SDL_GPU_TEXTURETYPE_2D;
		texture.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
		texture.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
		texture.width = width;
		texture.height = height;
		texture.layer_count_or_depth = texture.num_levels = 1;
		texture.sample_count = SDL_GPU_SAMPLECOUNT_1;
		out.binding.texture = SDL_CreateGPUTexture(device, &texture);
		texture_created = out.binding.texture != nullptr;
		if (!out.binding.texture) return false;
		SDL_GPUSamplerCreateInfo sampler{};
		sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
		sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
		out.binding.sampler = SDL_CreateGPUSampler(device, &sampler);
		if (!out.binding.sampler) return false;

		// Aligned staging rows do not change the logical texture-byte charge.
		const uint32_t pitch = (width * 4u + 255u) & ~255u;
		SDL_GPUTransferBufferCreateInfo staging{};
		staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
		staging.size = pitch * height;
		auto* transfer = SDL_CreateGPUTransferBuffer(device, &staging);
		if (!transfer) return false;
		auto* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device, transfer, false));
		if (!mapped) {
			SDL_ReleaseGPUTransferBuffer(device, transfer);
			return false;
		}
		for (int y = 0; y < height; ++y) {
			auto* row = reinterpret_cast<uint32_t*>(mapped + y * pitch);
			const int sy = (2 * y + 1) * tile.height / (2 * height);
			const auto* source = tile.pixels.data() + sy * tile.width;
			if (width == tile.width) std::memcpy(row, source, width * 4u);
			else for (int x = 0; x < width; ++x) row[x] = source[(2 * x + 1) * tile.width / (2 * width)];
		}
		SDL_UnmapGPUTransferBuffer(device, transfer);
		auto* pass = SDL_BeginGPUCopyPass(cmd);
		if (pass) {
			SDL_GPUTextureTransferInfo from{};
			from.transfer_buffer = transfer;
			from.pixels_per_row = pitch / 4;
			from.rows_per_layer = height;
			SDL_GPUTextureRegion to{};
			to.texture = out.binding.texture;
			to.w = width; to.h = height; to.d = 1;
			SDL_UploadToGPUTexture(pass, &from, &to, false);
			SDL_EndGPUCopyPass(pass);
		}
		SDL_ReleaseGPUTransferBuffer(device, transfer);
		return pass != nullptr;
	}

public:
	enum class collection { not_needed, failed, idle };

	class retirement {
		std::mutex mutex;
		// Multiple contexts may have uploaded the same immutable tile.
		std::multimap<std::weak_ptr<ovg_color_tile>, slot, std::owner_less<>> pending;

		void reclaim(SDL_GPUDevice* device) {
			for (auto& entry : pending) entry.second.release(device);
			pending.clear();
		}

	public:
		// The renderer wrappers borrow the SDL device. Keep the charge ledger
		// on the device itself so even a failed teardown wait cannot strand it.
		static retirement* attach(SDL_GPUDevice* device) {
			const auto props = SDL_GetGPUDeviceProperties(device);
			if (!props || !SDL_LockProperties(props)) return nullptr;
			constexpr auto key = "ovg.gpu.color_tile_retirement";
			auto* result = static_cast<retirement*>(SDL_GetPointerProperty(props, key, nullptr));
			if (!result) {
				result = new (std::nothrow) retirement;
				if (result && !SDL_SetPointerPropertyWithCleanup(props, key, result, cleanup, nullptr))
					result = nullptr;
			}
			SDL_UnlockProperties(props);
			return result;
		}

		static void SDLCALL cleanup(void*, void* value) {
			auto* state = static_cast<retirement*>(value);
			// Raw resources were handed back by the wrapper before the SDL
			// device is destroyed. Here only the accounting remains.
			for (auto& entry : state->pending) entry.second.refund();
			delete state;
		}

		void defer(slot_map& from) {
			const std::lock_guard lock(mutex);
			pending.merge(from); // Transfers map nodes without allocating.
		}

		collection wait(SDL_GPUDevice* device, bool force) {
			const std::lock_guard lock(mutex);
			if (!force && pending.empty()) return collection::not_needed;
			if (!SDL_WaitForGPUIdle(device)) return collection::failed;
			reclaim(device);
			return collection::idle;
		}

		void reclaim_idle(SDL_GPUDevice* device) {
			const std::lock_guard lock(mutex);
			reclaim(device);
		}

		void detach(SDL_GPUDevice* device, bool attempt_idle = true) {
			const std::lock_guard lock(mutex);
			if (attempt_idle && SDL_WaitForGPUIdle(device)) reclaim(device);
			else for (auto& entry : pending) entry.second.drop_handles(device);
		}
	};

	collection collect_result(SDL_GPUDevice* device, retirement* retired, bool force_wait = false) {
		const bool needs_idle = force_wait || std::any_of(slots.begin(), slots.end(),
			[](const auto& item) {
				return (item.first.expired() || item.second.failed) && item.second.binding.texture;
			});
		const auto result = retired ? retired->wait(device, needs_idle) : !needs_idle
			? collection::not_needed : SDL_WaitForGPUIdle(device) ? collection::idle : collection::failed;
		if (result == collection::failed) return result;
		for (auto it = slots.begin(); it != slots.end();) {
			auto& item = it->second;
			const bool expired = it->first.expired();
			if (result == collection::idle && (expired || item.failed)) item.release(device);
			if (expired && !item.binding.texture) it = slots.erase(it);
			else ++it;
		}
		return result;
	}

	bool collect(SDL_GPUDevice* device, retirement* retired, bool force_wait = false) {
		return collect_result(device, retired, force_wait) == collection::idle;
	}

	// False specifically means SDL failed to return a texture handle. A
	// managed Vulkan owner must not treat that implicit-submit path as an
	// ordinary glyph miss; bind() still retains the legacy placeholder contract.
	bool prepare(SDL_GPUDevice* device, SDL_GPUCommandBuffer* cmd, retirement* retired,
		const std::shared_ptr<ovg_color_tile>& tile) {
		auto [it, inserted] = slots.try_emplace(tile);
		auto& item = it->second;
		bindings[tile.get()] = &item;
		auto& budget = *tile->budget;
		if (!inserted) {
			if (!item.retry_at_bytes) return true; // Immutable upload or memoized upload failure.
			const auto used = budget.gpu_bytes.load();
			if (used > budget.gpu_limit || item.retry_at_bytes > budget.gpu_limit - used) return true;
		}
		if (!retired) { // No safe accounting lifetime: do not create a native texture.
			item.failed = true;
			++budget.upload_failures;
			return true;
		}
		int width = tile->width, height = tile->height;
		const int minimum = std::min(tile->raster_size, 64);
		const int min_w = std::max(1, width * minimum / tile->raster_size);
		const int min_h = std::max(1, height * minimum / tile->raster_size);
		bool texture_created = false;
		for (;;) {
			const size_t bytes = size_t(width) * height * 4;
			if (budget.reserve(budget.gpu_bytes, budget.gpu_limit, bytes)) {
				item.retry_at_bytes = 0;
				item.budget = tile->budget;
				item.bytes = bytes;
				if (upload(device, cmd, item, *tile, width, height, texture_created)) {
					item.next_encoded = encoded;
					encoded = &item;
					return true;
				}
				item.release(device); // No copy reached the command buffer.
				break;
			}
			if (width == min_w && height == min_h) {
				if (!item.retry_at_bytes) ++budget.gpu_budget_misses;
				item.retry_at_bytes = bytes;
				return true;
			}
			// Reuse the bounded CPU raster at lower texture density. UVs, box
			// and pen advance stay the same, including when the cache is shared.
			width = std::max(min_w, width / 2);
			height = std::max(min_h, height / 2);
		}
		item.failed = true;
		++budget.upload_failures;
		return texture_created;
	}

	bool bind(const vg_image_t* image, SDL_GPUTextureSamplerBinding& binding) const {
		const auto it = bindings.find(image);
		if (it == bindings.end()) return false;
		const auto& item = *it->second;
		if (!item.failed && item.binding.texture) binding = item.binding;
		return true; // A failed tile keeps the renderer's white placeholder.
	}

	void submitted(bool ok) {
		while (encoded) {
			auto* item = encoded;
			encoded = item->next_encoded;
			item->next_encoded = nullptr;
			if (!ok) {
				item->failed = true;
				++item->budget->upload_failures;
			}
		}
		bindings.clear();
	}

	void close(SDL_GPUDevice* device, retirement* retired, bool attempt_idle = true, bool idle_confirmed = false) {
		const bool idle = idle_confirmed || (attempt_idle && (retired
			? retired->wait(device, true) == collection::idle : SDL_WaitForGPUIdle(device)));
		if (idle) {
			for (auto& entry : slots) entry.second.release(device);
		} else if (retired) {
			std::erase_if(slots, [](const auto& entry) { return !entry.second.binding.texture; });
			retired->defer(slots);
		}
		bindings.clear();
		encoded = nullptr;
		slots.clear();
	}
};
