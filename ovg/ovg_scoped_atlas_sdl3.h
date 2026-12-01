#pragma once

#include <SDL3/SDL_gpu.h>
#include <limits>
#include <unordered_map>

#include "ovg_text_gradient.h"

// O3 atlas pages never enter the renderer's legacy image-ID map.  A legacy
// descriptor can carry an ID from another context, even on the same device.
template<class Texture>
class ovg_sdl3_scoped_atlases {
public:
	struct page {
		std::weak_ptr<ovg_image_data> owner;
		Texture* texture = nullptr;
		uint64_t revision = 0;
		bool committed = false;
		bool referenced = false;
		bool upload_pending = true;
	};

	template<class Destroy>
	void begin_frame(Destroy destroy) {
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
		ovg_scoped_atlas atlas{};
		const uint64_t row = static_cast<uint64_t>(desc.width) * bpp;
		if (!ovg_get_scoped_atlas(canvas, desc.img, atlas) || atlas.owner.expired() ||
			!desc.pixels || desc.is_destroy || format == SDL_GPU_TEXTUREFORMAT_INVALID ||
			!desc.width || !desc.height || desc.width > (std::numeric_limits<int>::max)() ||
			desc.height > (std::numeric_limits<int>::max)() || row > UINT32_MAX / desc.height ||
			(desc.stride && desc.stride < row) || desc.x || desc.y ||
			(desc.w && desc.w != desc.width) || (desc.h && desc.h != desc.height))
			return nullptr;

		// Control-block identity protects against reuse of an atlas address.
		if (p.owner.owner_before(atlas.owner) || atlas.owner.owner_before(p.owner) ||
			(p.texture && (p.texture->width != static_cast<int>(desc.width) ||
				p.texture->height != static_cast<int>(desc.height) || p.texture->format != format))) {
			destroy(p.texture);
			p.texture = nullptr;
			p.committed = false;
			p.owner = atlas.owner;
		}
		if (p.texture && p.committed && p.revision == atlas.revision) {
			p.upload_pending = false;
			return nullptr;
		}
		if (!p.texture)
			p.texture = create(static_cast<int>(desc.width), static_cast<int>(desc.height), format);
		// Never acknowledge this revision until its copy is encoded and the
		// frame submits. A failed upload also must not draw old page contents.
		p.committed = false;
		p.revision = atlas.revision;
		return p.texture ? &p : nullptr;
	}

	const page* find(const vg_image_t* image) const {
		const auto it = pages.find(image);
		return it != pages.end() && it->second.referenced ? &it->second : nullptr;
	}

	bool text_masks_ready(const ovg_draw_data_t& data) const {
		for (size_t i = 0; i < data.count; ++i) {
			const auto& command = data.d[i];
			if (command.vg.stype != DRAW_VG) continue;
			const auto* key = ovg_text_atlas_page(command.vg);
			if (!key) continue;
			const auto* p = find(key);
			if (!p || p->upload_pending || !p->texture || !p->texture->texture || !p->texture->sampler)
				return SDL_SetError("Required text coverage atlas page is not ready");
		}
		return true;
	}

	void finish_frame(bool submitted) {
		if (!submitted) return;
		for (auto& [image, p] : pages)
			if (p.referenced && !p.upload_pending)
				p.committed = true;
	}

	template<class Destroy>
	void clear(Destroy destroy) {
		for (auto& [image, p] : pages)
			destroy(p.texture);
		pages.clear();
	}

private:
	// Node addresses are stable through rehash while OVG's batched upload
	// holds pointers to upload_pending.
	std::unordered_map<const vg_image_t*, page> pages;
};
