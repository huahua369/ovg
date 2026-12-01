#pragma once

struct ovg_image_data;

namespace ovg {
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
