#pragma once

#include <SDL3/SDL_gpu.h>
#include <cstring>
#include <limits>
#include <unordered_map>

#include "ovg_atlas_writes.h"
#include "ovg_text_gradient.h"

// O3 atlas pages never enter the renderer's legacy image-ID map.  A legacy
// descriptor can carry an ID from another context, even on the same device.
inline bool ovg_atlas_rebuild_error() {
	return SDL_SetError("Vulkan atlas submission failed; recreate the GPU device");
}

template<class Texture>
class ovg_sdl3_scoped_atlases {
	enum class outcome { untouched, cancelled, submitted, failed };

public:
	struct page {
		std::weak_ptr<ovg_image_data> owner;
		Texture* texture = nullptr;
		uint64_t revision = 0;
		bool committed = false;
		bool referenced = false;
		bool upload_pending = true;
		uint64_t candidate_revision = 0;
		bool candidate_known = false;
		bool uploading = false;
		std::optional<ovg::atlas_write_rect> region;
	};

	template<class Destroy>
	void begin_frame(SDL_GPUDevice* gpu, const ovg_text_atlas_test_options* options, Destroy destroy) {
		const char* driver = SDL_GetGPUDeviceDriver(gpu);
		vulkan = driver && std::strcmp(driver, "vulkan") == 0;
		test = options ? *options : ovg_text_atlas_test_options{};
		result = outcome::untouched;
		for (auto it = pages.begin(); it != pages.end();) {
			if (it->second.owner.expired()) {
				destroy(it->second.texture);
				it = pages.erase(it);
			} else {
				it->second.referenced = false;
				++it;
			}
		}
	}

	template<class Create, class Destroy>
	page* prepare(rvg_t* canvas, const vg_image_desc_t& desc, SDL_GPUTextureFormat format,
		uint32_t bpp, Create create, Destroy destroy) {
		auto& p = pages[desc.img];
		p.referenced = true;
		p.upload_pending = true;
		p.uploading = false;
		p.region.reset();
		ovg_scoped_atlas atlas{};
		const uint64_t row = static_cast<uint64_t>(desc.width) * bpp;
		if (!ovg_get_scoped_atlas(canvas, desc.img, atlas) ||
			!desc.pixels || desc.is_destroy || format == SDL_GPU_TEXTUREFORMAT_INVALID ||
			!bpp || !desc.width || !desc.height || desc.width > (std::numeric_limits<int>::max)() ||
			desc.height > (std::numeric_limits<int>::max)() || row > UINT32_MAX / desc.height ||
			(desc.stride && desc.stride < row) || desc.x || desc.y ||
			(desc.w && desc.w != desc.width) || (desc.h && desc.h != desc.height))
			return nullptr;
		const auto source = atlas.owner.lock();
		if (!source) return nullptr;

		// Control-block identity protects against reuse of an atlas address.
		if (p.owner.owner_before(atlas.owner) || atlas.owner.owner_before(p.owner) ||
			(p.texture && (p.texture->width != static_cast<int>(desc.width) ||
				p.texture->height != static_cast<int>(desc.height) || p.texture->format != format))) {
			destroy(p.texture);
			p.texture = nullptr;
			p.committed = false;
			p.owner = atlas.owner;
		}
		const auto stride = desc.stride ? desc.stride : row;
		const bool known = !vulkan ||
			(bpp == 4 && format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM && desc.pixels == source->data &&
				source->format == 1 && source->stride > 0 && uint64_t(source->stride) == stride &&
				atlas.changes && !atlas.changes->has_writable_alias());
		if (p.texture && p.committed && known && p.revision == atlas.revision) {
			p.upload_pending = false;
			return nullptr;
		}
		if (vulkan && !test.force_full && p.texture && p.committed && known) {
			const auto dirty = atlas.changes->region_since(p.revision, atlas.revision);
			if (dirty && dirty->x >= 0 && dirty->y >= 0 && dirty->w > 0 && dirty->h > 0 &&
				uint64_t(dirty->x) + dirty->w <= desc.width &&
				uint64_t(dirty->y) + dirty->h <= desc.height &&
				(uint32_t(dirty->w) < desc.width || uint32_t(dirty->h) < desc.height))
				p.region = dirty;
		}
		if (!p.texture)
			p.texture = create(static_cast<int>(desc.width), static_cast<int>(desc.height), format);
		p.candidate_revision = atlas.revision;
		p.candidate_known = known;
		p.uploading = p.texture != nullptr;
		return p.texture ? &p : nullptr;
	}

	void copy_encoded(bool partial, size_t bytes, SDL_GPUTexture* texture) const {
		if (test.uploads) {
			++(partial ? test.uploads->partial_copies : test.uploads->full_copies);
			test.uploads->bytes += bytes;
			if (partial && !test.uploads->first_partial_texture)
				test.uploads->first_partial_texture = texture;
		}
	}

	void sample_previous_fence(SDL_GPUDevice* gpu, SDL_GPUFence* fence) const {
		if (fence && test.uploads && test.uploads->partial_copies)
			test.uploads->previous_frame_in_flight = !SDL_QueryGPUFence(gpu, fence);
	}
	bool is_vulkan() const { return vulkan; }
	bool inject_cancel() const { return test.cancel_after_uploads; }
	bool inject_copies_only() const { return test.submit_copies_only; }
	bool inject_failed_cancel() const { return test.cancel_after_uploads && test.simulate_failed_cancel; }
	void quarantine_staging(size_t count) const { if (test.uploads) test.uploads->quarantined_staging_slots = count; }
	void note_cancel(bool confirmed) { result = confirmed ? outcome::cancelled : outcome::failed; }
	void note_submit(bool confirmed) { result = confirmed ? outcome::submitted : outcome::failed; }

	const page* find(const vg_image_t* image) const {
		const auto it = pages.find(image);
		return it != pages.end() && it->second.referenced ? &it->second : nullptr;
	}

	bool ready(rvg_t* canvas, const ovg_draw_data_t& data) const {
		for (size_t i = 0; i < data.count; ++i) {
			const auto& command = data.d[i];
			const vg_image_t* key = nullptr;
			if (command.vg.stype == DRAW_VG) {
				key = ovg_text_atlas_page(command.vg);
			} else if (vulkan && command.g.stype == DRAW_GEOM && command.g.texture) {
				// Only actual scoped draw dependencies are required. Atlas
				// descriptors left by a glyph that fell back to a mesh are not.
				auto* image = static_cast<vg_image_t*>(command.g.texture);
				ovg_scoped_atlas atlas{};
				if (find(image) || (ovg_get_scoped_atlas(canvas, image, atlas) && atlas.raster_scoped))
					key = image;
			}
			if (!key) continue;
			if (!usable(find(key)))
				return SDL_SetError("Required text coverage atlas page is not ready");
		}
		return true;
	}

	void finish_frame() {
		for (auto& [image, p] : pages) {
			if (result == outcome::failed && vulkan) {
				// SDL's submit may have repointed even untouched atlas handles
				// during defragmentation. Do not reuse any device baselines.
				p.committed = false;
			} else if (!p.referenced || !p.uploading || p.upload_pending) {
				continue;
			} else if (result == outcome::submitted) {
				p.committed = p.candidate_known;
				p.revision = p.candidate_revision;
			} else if (result == outcome::failed) {
				p.committed = false;
			}
		}
		test = {};
	}

	template<class Destroy>
	void clear(Destroy destroy) {
		for (auto& [image, p] : pages)
			destroy(p.texture);
		pages.clear();
	}

private:
	static bool usable(const page* p) {
		return p && !p->upload_pending && p->texture && p->texture->texture && p->texture->sampler;
	}
	bool vulkan = false;
	outcome result = outcome::untouched;
	ovg_text_atlas_test_options test{};
	// Node addresses are stable through rehash while OVG's batched upload
	// holds pointers to upload_pending.
	std::unordered_map<const vg_image_t*, page> pages;
};
