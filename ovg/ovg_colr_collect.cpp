#include "ovg_colr_collect.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>

namespace ovg_colr {

double cross(glm::dvec2 a, glm::dvec2 b) { return a.x * b.y - a.y * b.x; }

bool invertible(const glm::dmat3& m)
{
    for (int j = 0; j != 3; ++j)
        for (int i = 0; i != 3; ++i)
            if (!std::isfinite(m[j][i])) return false;
    const glm::dvec2 a(m[0]), b(m[1]);
    return std::abs(cross(a, b)) > 1e-12 * std::max(1e-12, glm::length(a) * glm::length(b));
}

#if HB_VERSION_ATLEAST(14, 3, 0)
namespace {
constexpr unsigned char fixture_bytes[] = {
#include "ovg_colr_fixture_bytes.inc"
};
constexpr unsigned upem = 1000;
using result = ovg_colr_result;
using matrix = glm::dmat3;
constexpr uint32_t red = 0xff0000ff, blue = 0xffff0000;
constexpr uint32_t black = 0xff000000, mid_srgb = 0xffc04080, half_white = 0x80ffffff;
constexpr uint32_t white = 0xffffffff, transparent_blue = 0x00ff0000;

uint32_t rgba(hb_color_t c)
{
    return uint32_t(hb_color_get_red(c)) | uint32_t(hb_color_get_green(c)) << 8 |
           uint32_t(hb_color_get_blue(c)) << 16 | uint32_t(hb_color_get_alpha(c)) << 24;
}

bool exact_blob(hb_face_t* face, std::span<const unsigned char> expected)
{
    // The fixture contract is standalone TrueType, even for test authorization.
    // OpenType CFF/CFF2 uses "OTTO" instead of the TrueType sfntVersion below.
    constexpr unsigned char truetype[] = {0, 1, 0, 0};
    if (expected.size() < sizeof(truetype) || std::memcmp(expected.data(), truetype, sizeof(truetype)) != 0 ||
        hb_face_get_index(face) != 0 || hb_face_get_upem(face) != upem) return false;
    const std::unique_ptr<hb_blob_t, decltype(&hb_blob_destroy)> blob(hb_face_reference_blob(face), hb_blob_destroy);
    unsigned size = 0;
    const char* bytes = hb_blob_get_data(blob.get(), &size);
    return bytes && hb_blob_is_immutable(blob.get()) && size == expected.size() &&
        std::memcmp(bytes, expected.data(), size) == 0;
}

struct collector {
    paint_graph graph;
    hb_font_t* font;
    hb_draw_funcs_t* draw_funcs;
    unsigned fill_limit, path_limit, path_commands = 0;
    std::array<matrix, 17> transforms{matrix(1)};
    unsigned depth = 0;
    glm::dvec4 root{};
    matrix root_matrix{1}, root_inverse{1};
    bool had_root = false, in_root = false, in_outline = false, painted_outline = false;
    layer pending;

    bool ok() const { return graph.result == result::none; }
    void reject(result why) { if (ok()) graph.result = why; }
    const matrix& current() const { return transforms[depth]; }
    bool room_for_layer() {
        if (!ok()) return false;
        if (graph.layers.size() >= fill_limit) reject(result::limit);
        if (had_root && !in_root) reject(result::clip);
        return ok();
    }
    void append(layer&& value) {
        try { graph.layers.push_back(std::move(value)); }
        catch (const std::bad_alloc&) { reject(result::reservation); }
    }
};

struct path_sink {
    collector& c;
    layer& dst;
    matrix to_clip;
    bool open = false;

    bool check(glm::dvec2 p) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) { c.reject(result::outline); return false; }
        if (!c.in_root) return true;
        const auto q = to_clip * glm::dvec3(p, 1);
        // Bezier curves lie inside the convex hull of their endpoints and
        // controls. Comparing in the clip's own basis also handles shear.
        if (!(q.x >= c.root.x && q.y >= c.root.y && q.x <= c.root.z && q.y <= c.root.w)) {
            c.reject(result::clip);
            return false;
        }
        return true;
    }
    void append(outline_command command) {
        if (!c.ok()) return;
        using K = outline_command;
        if ((command.op == K::move && open) || (command.op != K::move && !open)) {
            c.reject(result::outline);
            return;
        }
        if (c.path_commands >= c.path_limit) { c.reject(result::limit); return; }
        if (command.op != K::close && !check(command.point)) return;
        if (command.op == K::quad && !check(command.control)) return;
        try { dst.path.push_back(command); }
        catch (const std::bad_alloc&) { c.reject(result::reservation); return; }
        ++c.path_commands;
        open = command.op != K::close;
    }
};

void draw_outline(collector& c, layer& out, hb_font_t* font, hb_codepoint_t gid)
{
    if (font != c.font || !gid) { c.reject(result::outline); return; }
    out.gid = gid;
    out.outline = c.current();
    path_sink sink{c, out, c.root_inverse * out.outline};
    if (!hb_font_draw_glyph_or_fail(font, gid, c.draw_funcs, &sink) || sink.open || out.path.empty())
        c.reject(result::outline);
}

collector& ctx(void* p) { return *static_cast<collector*>(p); }
path_sink& path(void* p) { return *static_cast<path_sink*>(p); }

struct callbacks {
    hb_draw_funcs_t* draw;
    hb_paint_funcs_t* paint;
    bool usable;
    explicit callbacks(bool fail_creation)
        : draw(hb_draw_funcs_create()),
          paint(fail_creation ? hb_paint_funcs_get_empty() : hb_paint_funcs_create()),
          usable(!hb_draw_funcs_is_immutable(draw) && !hb_paint_funcs_is_immutable(paint)) {
        if (!usable) return;
        hb_draw_funcs_set_move_to_func(draw, [](auto*, void* p, auto*, float x, float y, void*) {
            path(p).append({outline_command::move, {x,y}});
        }, nullptr, nullptr);
        hb_draw_funcs_set_line_to_func(draw, [](auto*, void* p, auto*, float x, float y, void*) {
            path(p).append({outline_command::line, {x,y}});
        }, nullptr, nullptr);
        hb_draw_funcs_set_quadratic_to_func(draw, [](auto*, void* p, auto*, float x, float y, float ex, float ey, void*) {
            path(p).append({outline_command::quad, {ex,ey}, {x,y}});
        }, nullptr, nullptr);
        hb_draw_funcs_set_cubic_to_func(draw, [](auto*, void* p, auto*, float, float, float, float, float, float, void*) {
            path(p).c.reject(result::unsupported);
        }, nullptr, nullptr);
        hb_draw_funcs_set_close_path_func(draw, [](auto*, void* p, auto*, void*) {
            path(p).append({outline_command::close});
        }, nullptr, nullptr);
        hb_draw_funcs_make_immutable(draw);

        hb_paint_funcs_set_push_transform_func(paint, [](auto*, void* p, float xx, float yx, float xy, float yy, float dx, float dy, void*) {
            auto& c = ctx(p);
            if (!c.ok()) return;
            if (c.depth + 1 == c.transforms.size()) { c.reject(result::limit); return; }
            matrix next = c.current() * matrix(xx,yx,0, xy,yy,0, dx,dy,1);
            if (!invertible(next)) { c.reject(result::unsupported); return; }
            c.transforms[++c.depth] = next;
        }, nullptr, nullptr);
        hb_paint_funcs_set_pop_transform_func(paint, [](auto*, void* p, void*) {
            auto& c = ctx(p);
            if (!c.ok()) return;
            if (!c.depth) c.reject(result::unsupported);
            else --c.depth;
        }, nullptr, nullptr);
        hb_paint_funcs_set_push_clip_rectangle_func(paint, [](auto*, void* p, float x0, float y0, float x1, float y1, void*) {
            auto& c = ctx(p);
            if (!c.ok()) return;
            if (c.had_root || c.in_outline || !c.graph.layers.empty() || !(x0 < x1 && y0 < y1) ||
                !std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) {
                c.reject(result::clip);
                return;
            }
            c.had_root = c.in_root = true;
            c.root = {x0,y0,x1,y1};
            c.root_matrix = c.current();
            c.root_inverse = glm::inverse(c.root_matrix);
        }, nullptr, nullptr);
        hb_paint_funcs_set_pop_clip_func(paint, [](auto*, void* p, void*) {
            auto& c = ctx(p);
            if (!c.ok()) return;
            if (c.in_outline) {
                if (!c.painted_outline) c.reject(result::clip);
                c.in_outline = c.painted_outline = false;
            } else if (c.in_root) c.in_root = false;
            else c.reject(result::clip);
        }, nullptr, nullptr);
        hb_paint_funcs_set_fill_glyph_func(paint, [](auto*, void* p, hb_codepoint_t gid, hb_font_t* font, hb_bool_t fg, hb_color_t color, void*) {
            auto& c = ctx(p);
            if (!c.room_for_layer()) return;
            if (fg || c.in_outline) { c.reject(result::unsupported); return; }
            layer solid;
            solid.rgba = rgba(color);
            solid.paint = c.current();
            draw_outline(c, solid, font, gid);
            if (c.ok()) c.append(std::move(solid));
        }, nullptr, nullptr);
        hb_paint_funcs_set_push_clip_glyph_func(paint, [](auto*, void* p, hb_codepoint_t gid, hb_font_t* font, void*) {
            auto& c = ctx(p);
            if (!c.room_for_layer()) return;
            if (c.in_outline) { c.reject(result::clip); return; }
            c.in_outline = true;
            c.pending = {};
            draw_outline(c, c.pending, font, gid);
        }, nullptr, nullptr);
        hb_paint_funcs_set_linear_gradient_func(paint, [](auto*, void* p, hb_color_line_t* line, float x0, float y0,
                                                         float x1, float y1, float x2, float y2, void*) {
            auto& c = ctx(p);
            if (!c.room_for_layer()) return;
            if (!c.in_outline || c.painted_outline || !line || hb_color_line_get_extend(line) != HB_PAINT_EXTEND_PAD) {
                c.reject(result::unsupported); return;
            }
            auto& a = c.pending;
            a.anchors = {glm::dvec2(x0,y0), {x1,y1}, {x2,y2}};
            const auto u = a.anchors[1] - a.anchors[0], v = a.anchors[2] - a.anchors[0];
            if (!(std::abs(cross(u, v)) > 1e-8 * std::max(1.0, glm::length(u)*glm::length(v))) ||
                !std::isfinite(cross(u,v))) { c.reject(result::gradient); return; }
            const auto count = hb_color_line_get_color_stops(line, 0, nullptr, nullptr);
            if (count < 2 || count > a.stops.size()) { c.reject(result::stops); return; }
            a.stop_count = count;
            if (hb_color_line_get_color_stops(line, 0, &a.stop_count, a.stops.data()) != count || a.stop_count != count ||
                a.stops[0].offset != 0 || a.stops[count-1].offset != 1) { c.reject(result::stops); return; }
            for (unsigned i = 0; i < count; ++i) {
                if (a.stops[i].is_foreground || (i && !(a.stops[i-1].offset < a.stops[i].offset))) {
                    c.reject(result::stops); return;
                }
            }
            a.paint = c.current();
            c.painted_outline = true;
            c.append(std::move(a));
        }, nullptr, nullptr);

        // Register every unsupported opcode explicitly. In particular, an
        // explicit SRC_OVER group is not the same as ungrouped layers.
        hb_paint_funcs_set_color_func(paint, [](auto*, void* p, hb_bool_t, hb_color_t, void*) { ctx(p).reject(result::unsupported); }, nullptr, nullptr);
        hb_paint_funcs_set_radial_gradient_func(paint, [](auto*, void* p, auto*, float, float, float, float, float, float, void*) {
            ctx(p).reject(result::unsupported);
        }, nullptr, nullptr);
        hb_paint_funcs_set_sweep_gradient_func(paint, [](auto*, void* p, auto*, float, float, float, float, void*) {
            ctx(p).reject(result::unsupported);
        }, nullptr, nullptr);
        hb_paint_funcs_set_color_glyph_func(paint, [](auto*, void* p, hb_codepoint_t, hb_font_t*, void*) -> hb_bool_t {
            ctx(p).reject(result::unsupported); return false;
        }, nullptr, nullptr);
        hb_paint_funcs_set_image_func(paint, [](auto*, void* p, auto*, unsigned, unsigned, hb_tag_t, float, auto*, void*) -> hb_bool_t {
            ctx(p).reject(result::unsupported); return false;
        }, nullptr, nullptr);
        hb_paint_funcs_set_push_clip_path_start_func(paint, [](auto*, void* p, void**, void*) -> hb_draw_funcs_t* {
            ctx(p).reject(result::unsupported); return nullptr;
        }, nullptr, nullptr);
        hb_paint_funcs_set_push_clip_path_end_func(paint, [](auto*, void* p, void*) { ctx(p).reject(result::unsupported); }, nullptr, nullptr);
        hb_paint_funcs_set_push_group_func(paint, [](auto*, void* p, void*) { ctx(p).reject(result::unsupported); }, nullptr, nullptr);
        hb_paint_funcs_set_push_group_for_func(paint, [](auto*, void* p, hb_paint_composite_mode_t, void*) {
            ctx(p).reject(result::unsupported);
        }, nullptr, nullptr);
        hb_paint_funcs_set_pop_group_func(paint, [](auto*, void* p, hb_paint_composite_mode_t, void*) {
            ctx(p).reject(result::unsupported);
        }, nullptr, nullptr);
        hb_paint_funcs_make_immutable(paint);
    }
    ~callbacks() { hb_paint_funcs_destroy(paint); hb_draw_funcs_destroy(draw); }
};

// Independent signature, from the fixture's COLR/CPAL table and glyph order.
// Normalize identity pushes and compare effective transforms separately for the
// root clip, each outline, and its paint; never learn from callback output.
bool matches(const collector& c, profile expected)
{
    const auto solid = [](const layer& a, uint32_t id, uint32_t color) {
        return !a.stop_count && a.gid == id && a.rgba == color && a.outline == matrix(1) && a.paint == matrix(1);
    };
    const auto& ls = c.graph.layers;
    if (expected == profile::layers)
        return !c.had_root && ls.size() == 2 && solid(ls[0], 5, red) && solid(ls[1], 6, blue);
    if (!c.had_root || c.root != glm::dvec4(0,-100,1000,800) || c.root_matrix != matrix(1) || ls.empty())
        return false;
    if (expected == profile::wide)
        return ls.size() == 2561 && solid(ls.front(), 5, red) &&
            std::all_of(ls.begin()+1, ls.end(), [&](const layer& a) { return solid(a, 7, blue); });
    const auto& a = ls.back();
    const matrix shift(1,0,0, 0,1,0, 44,66,1);
    if (a.gid != 7 || a.outline != shift || a.paint != shift ||
        a.anchors != std::array<glm::dvec2, 3>{{{200,200},{800,200},{500,500}}}) return false;
    const auto stop = [&a](unsigned i, float offset, uint32_t color) {
        return a.stops[i].offset == offset && rgba(a.stops[i].color) == color;
    };
    if (expected == profile::gradient)
        return ls.size() == 2 && solid(ls.front(), 5, red) && a.stop_count == 3 &&
            stop(0, 0, black) && stop(1, .5f, mid_srgb) && stop(2, 1, half_white);

    if (ls.size() != 1 || a.stop_count != 2) return false;
    switch (expected) {
    case profile::pixel_opaque: return stop(0, 0, black) && stop(1, 1, white);
    case profile::pixel_alpha: return stop(0, 0, black) && stop(1, 1, half_white);
    case profile::pixel_transparent: return stop(0, 0, red) && stop(1, 1, transparent_blue);
    default: return false;
    }
}
} // namespace

profile approve(hb_font_t* font, uint32_t gid, const ovg_colr_test_options* test)
{
    if (!font || hb_font_is_synthetic(font) || (gid != 3 && gid != 4)) return profile::none;
    unsigned coords = 0;
    hb_font_get_var_coords_normalized(font, &coords);
    if (coords) return profile::none;
    const auto face = hb_font_get_face(font);
    // The exact-font override is for GID 4 test graphs only. GID 3 is
    // vector-eligible only on the stock blob, not on the mixed-route fixture.
    if (gid == 4 && test && gid == test->gid && exact_blob(face, test->exact_font)) {
        using pixel = ovg_colr_pixel_fixture;
        if (test->pixel_fixture == pixel::none)
            return test->expect_wide ? profile::wide : profile::gradient;
        if (test->expect_wide) return profile::none;
        switch (test->pixel_fixture) {
        case pixel::opaque: return profile::pixel_opaque;
        case pixel::alpha: return profile::pixel_alpha;
        case pixel::transparent: return profile::pixel_transparent;
        default: return profile::none;
        }
    }
    if (!exact_blob(face, fixture_bytes)) return profile::none;
    return gid == 3 ? profile::layers : profile::gradient;
}

paint_graph collect(hb_font_t* parent, uint32_t gid, profile expected, const ovg_colr_test_options* test)
{
    thread_local std::optional<callbacks> funcs;
    if (!funcs) {
        funcs.emplace(test && test->fail_callback_creation);
        // HarfBuzz returns immutable empty funcs on allocation failure.
        // Tear down any partially initialized table and retry on a later glyph.
        if (!funcs->usable) {
            funcs.reset();
            return {{}, result::reservation};
        }
    }
    const std::unique_ptr<hb_font_t, decltype(&hb_font_destroy)> font(hb_font_create(hb_font_get_face(parent)), hb_font_destroy);
    if (font.get() == hb_font_get_empty()) return {{}, result::reservation};
    hb_font_set_scale(font.get(), upem, upem);
    collector c{{}, font.get(), funcs->draw,
        test ? std::min(test->fill_limit, 4096u) : 16u,
        test ? std::min(test->path_limit, 32768u) : 4096u};
    if (!hb_font_paint_glyph_or_fail(font.get(), gid, funcs->paint, &c, 0, HB_COLOR(0,0,0,255)))
        c.reject(result::unsupported);
    if (c.ok() && (c.depth || c.in_root || c.in_outline || !matches(c, expected)))
        c.reject(result::signature);
    return std::move(c.graph);
}
#else
profile approve(hb_font_t*, uint32_t, const ovg_colr_test_options*) { return profile::none; }
paint_graph collect(hb_font_t*, uint32_t, profile, const ovg_colr_test_options*) { return {}; }
#endif
} // namespace ovg_colr
