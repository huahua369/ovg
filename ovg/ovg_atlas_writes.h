#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

struct ovg_image_data;
struct vg_image_t;
struct glyph_atlas_entry;
class image_cache_cx;

namespace ovg {
struct atlas_write_rect {
    int x, y, w, h; // Nonempty and clipped to the page.
};

// Owned by one page/packer, used only on the font-cache owner thread. Known
// writes occupy a contiguous suffix of the page's version history.
class atlas_page_changes {
public:
    static constexpr std::size_t capacity = 128;

    const uint64_t& revision() const noexcept { return revision_; }
    bool has_writable_alias() const noexcept { return writable_alias_; }
    void record(atlas_write_rect rect) noexcept {
        ++revision_;
        if (writable_alias_) return;
        history_[revision_ % capacity] = rect;
        if (count_ < capacity) ++count_;
    }
    void invalidate() noexcept {
        ++revision_;
        count_ = 0;
    }
    void expose_writable_alias() noexcept {
        writable_alias_ = true;
        invalidate();
    }

    // Call only for matching page ownership and dimensions. nullopt means no
    // safe partial upload. An unchanged, fully tracked page needs no query.
    std::optional<atlas_write_rect> region_since(uint64_t committed, uint64_t current) const noexcept {
        if (has_writable_alias() || !committed || current != revision_ || committed >= current ||
            current - committed > count_) return std::nullopt;
        auto rect = history_[current % capacity];
        for (auto i = current - 1; i > committed; --i) {
            const auto& r = history_[i % capacity];
            const int right = (std::max)(rect.x + rect.w, r.x + r.w);
            const int bottom = (std::max)(rect.y + rect.h, r.y + r.h);
            rect.x = (std::min)(rect.x, r.x);
            rect.y = (std::min)(rect.y, r.y);
            rect.w = right - rect.x;
            rect.h = bottom - rect.y;
        }
        return rect;
    }

private:
    std::array<atlas_write_rect, capacity> history_;
    uint64_t revision_{};
    std::size_t count_{};
    bool writable_alias_{};
};

struct atlas_page_ref {
    std::shared_ptr<ovg_image_data> image;
    const atlas_page_changes* changes{}; // Lifetime tied to image's owner.
};
atlas_page_ref retain_atlas_page(const image_cache_cx&, vg_image_t*);
atlas_page_ref retain_glyph_atlas_page(const glyph_atlas_entry&);

// Private experiment hook. A synchronous scope on the font-cache owner thread
// observes the clipped destination of each RGBA blit, after the pixels are written.
// This is not a complete mutation journal (e.g. LCD and external writes are not
// observed). Consumers must verify page versions and fall back on any gap.
class scoped_atlas_writes {
public:
    using callback = void (*)(void*, ovg_image_data*, int x, int y, int w, int h) noexcept;
    scoped_atlas_writes(callback report, void* user) noexcept;
    ~scoped_atlas_writes();
    scoped_atlas_writes(const scoped_atlas_writes&) = delete;
    scoped_atlas_writes& operator=(const scoped_atlas_writes&) = delete;

    static void notify(ovg_image_data*, int x, int y, int w, int h) noexcept;

private:
    callback report_;
    void* user_;
    const scoped_atlas_writes* prev_;
};
} // namespace ovg
