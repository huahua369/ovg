#include "ovg_colr_mesh.h"
#include "ovg_colr_gradient.h"
#include <tesselator.h>
#include <algorithm>
#include <csetjmp>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>

namespace ovg_colr {
namespace {
using result = ovg_colr_result;
constexpr unsigned max_points = 8192, max_indices = 3 * 16384;
constexpr unsigned max_text_commands = 4096;
constexpr size_t tess_bytes = 512 * 1024;

bool valid_tess_point(glm::dvec2 p)
{
    return std::abs(p.x) <= TESS_MAX_VALID_INPUT_VALUE && std::abs(p.y) <= TESS_MAX_VALID_INPUT_VALUE;
}

struct flattened {
    vg_vector<glm::vec2> points;
    vg_vector<unsigned> ends;
    unsigned start = 0;
    explicit flattened(vg_allocator<glm::vec2> alloc) : points(alloc), ends(alloc) {}

    bool add(glm::dvec2 p, unsigned budget) {
        if (!valid_tess_point(p)) return false;
        const glm::vec2 q(p);
        if (points.size() > start && points.back() == q) return true;
        if (points.size() >= budget) return false;
        points.push_back(q);
        return true;
    }
    bool quad(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c, unsigned budget, int depth = 0) {
        // Midpoint error from the chord is |a - 2b + c| / 4, in device pixels.
        auto error = a - 2.0*b + c;
        if (glm::dot(error,error) <= 1.0) return add(c, budget);
        if (depth >= 18) return false;
        const auto ab = (a+b)*0.5, bc = (b+c)*0.5, mid = (ab+bc)*0.5;
        return quad(a, ab, mid, budget, depth+1) && quad(mid, bc, c, budget, depth+1);
    }
    bool close() {
        if (points.size() > start+1 && points.back() == points[start]) points.pop_back();
        if (points.size() - start < 3) return false;
        start = static_cast<unsigned>(points.size());
        ends.push_back(start);
        return true;
    }
};

bool flatten(flattened& out, const layer& input, const glm::dmat3& to_device, unsigned budget)
{
    auto project = [&](glm::dvec2 p) { return glm::dvec2(to_device * glm::dvec3(p,1)); };
    glm::dvec2 last{};
    for (const auto& command : input.path) {
        const auto p = project(command.point);
        switch (command.op) {
        case outline_command::move:
        case outline_command::line:
            if (!out.add(p, budget)) return false;
            break;
        case outline_command::quad:
            if (!out.quad(last, project(command.control), p, budget)) return false;
            break;
        case outline_command::close:
            if (!out.close()) return false;
            break;
        }
        last = p;
    }
    return !out.ends.empty() && out.start == out.points.size();
}

result flatten_text(flattened& out, std::span<const float> path, const glm::dmat3& to_device)
{
    // path_builder stores exact float opcodes and already flipped Y. Compare
    // tokens directly; converting malformed floats to integer enums is unsafe.
    const auto project = [&](size_t i) { return glm::dvec2(to_device * glm::dvec3(path[i], path[i+1], 1)); };
    glm::dvec2 last{};
    bool open = false;
    unsigned commands = 0;
    for (size_t i = 0; i < path.size();) {
        if (++commands > max_text_commands) return result::limit;
        const auto op = path[i++];
        if (op == static_cast<float>(path_type_et::e_close)) {
            if (!open) return result::outline;
            if (!out.close()) return result::tessellation;
            open = false;
            continue;
        }
        const bool move = op == static_cast<float>(path_type_et::e_vmove);
        const bool quad = op == static_cast<float>(path_type_et::e_quadratic);
        if (!move && !quad && op != static_cast<float>(path_type_et::e_vline)) return result::outline;
        const size_t coordinates = quad ? 4 : 2;
        if ((move ? open : !open) || path.size() - i < coordinates) return result::outline;
        for (size_t j = 0; j < coordinates; ++j)
            if (!std::isfinite(path[i+j])) return result::outline;
        const auto p = project(i + coordinates - 2);
        if (!valid_tess_point(p)) return result::tessellation;
        if (quad) {
            const auto control = project(i);
            if (!valid_tess_point(control) || !out.quad(last, control, p, max_points))
                return result::tessellation;
        }
        else if (!out.add(p, max_points)) return result::tessellation;
        i += coordinates;
        last = p;
        open = true;
    }
    return open ? result::outline : result::none;
}

// tess2's initial bucket constructor dereferences an allocation without
// checking it. Give this isolated call a capped arena and abort the C-only
// operation before returning a null pointer to the third-party allocator.
// The caller owns the whole arena; no C++ object lifetime crosses the jump.
struct tess_arena {
    std::byte* base;
    size_t capacity;
    size_t used = 0;
    std::jmp_buf on_exhaustion;
};

void* tess_alloc(void* user, unsigned size)
{
    auto& a = *static_cast<tess_arena*>(user);
    // tess2's context contains a jmp_buf, which can be more aligned than
    // std::max_align_t (Windows x64). Align addresses, not arena offsets.
    constexpr auto align = std::max(alignof(std::max_align_t), alignof(std::jmp_buf));
    size_t available = a.capacity - a.used;
    if (available < sizeof(size_t)) std::longjmp(a.on_exhaustion, 1);
    available -= sizeof(size_t);
    void* cursor = a.base + a.used + sizeof(size_t);
    auto* p = static_cast<std::byte*>(std::align(align, size, cursor, available));
    if (!p) std::longjmp(a.on_exhaustion, 1);
    const size_t length = size;
    std::memcpy(p - sizeof(length), &length, sizeof(length));
    a.used = static_cast<size_t>(p - a.base) + length;
    return p;
}

void* tess_realloc(void* user, void* old, unsigned size)
{
    void* p = tess_alloc(user, size);
    if (old) {
        size_t length;
        std::memcpy(&length, static_cast<std::byte*>(old) - sizeof(length), sizeof(length));
        std::memcpy(p, old, std::min(length, size_t(size)));
    }
    return p;
}

// Raw spans only here: even MSVC's debug vector iterators have destructors
// that an arena exhaustion jump must not bypass.
TESStesselator* tessellate(tess_arena& arena, const glm::vec2* points, const unsigned* ends, size_t count)
{
    arena.used = 0;
    if (setjmp(arena.on_exhaustion) != 0) return nullptr;
    TESSalloc alloc{};
    alloc.memalloc = tess_alloc;
    alloc.memrealloc = tess_realloc;
    alloc.memfree = [](void*, void*) {};
    alloc.userData = &arena;
    alloc.meshEdgeBucketSize = alloc.meshVertexBucketSize = alloc.meshFaceBucketSize =
        alloc.dictNodeBucketSize = alloc.regionBucketSize = 64;
    auto* t = tessNewTess(&alloc);
    if (!t) return nullptr;
    unsigned start = 0;
    for (size_t i = 0; i < count; ++i) {
        const unsigned end = ends[i];
        tessAddContour(t, 2, points + start, sizeof(glm::vec2), end - start);
        if (tessGetStatus(t) != TESS_STATUS_OK) return nullptr;
        start = end;
    }
    return tessTesselate(t, TESS_WINDING_NONZERO, TESS_POLYGONS, 3, 2, nullptr) ? t : nullptr;
}

struct tess_mesh {
    const TESSreal* points;
    const TESSindex* triangles;
    int nv, nt;
};

bool tessellate_layer(tess_mesh& output, tess_arena& arena, const flattened& points, const mesh& out)
{
    auto* t = tessellate(arena, points.points.data(), points.ends.data(), points.ends.size());
    if (!t) return false;
    output = {tessGetVertices(t), tessGetElements(t), tessGetVertexCount(t), tessGetElementCount(t)};
    const auto [p, triangles, nv, nt] = output;
    return p && triangles && nv > 0 && nt > 0 &&
        out.vertices.size() <= max_points && static_cast<unsigned>(nv) <= max_points - out.vertices.size() &&
        out.indices.size() <= max_indices && static_cast<unsigned>(nt) <= (max_indices - out.indices.size()) / 3;
}

template<class Sample>
result append_layer(mesh& out, const tess_mesh& input, uint32_t rgba, const vg_gradient_t& brush, Sample sample)
{
    const auto [p, triangles, nv, nt] = input;
    const auto vb = static_cast<int>(out.vertices.size()), ib = static_cast<int>(out.indices.size());
    for (int i = 0; i < nv; ++i) {
        const glm::vec2 xy(p[2*i],p[2*i+1]);
        const double t = sample(xy);
        if (!(std::abs(t) <= 1e8)) return result::gradient;
        out.vertices.push_back({xy, {static_cast<float>(t),0}, rgba});
    }
    for (int i = 0; i < nt*3; ++i) {
        if (triangles[i] < 0 || triangles[i] >= nv) return result::tessellation;
        out.indices.push_back(static_cast<uint32_t>(triangles[i]));
    }
    out.layers.push_back({{vb,nv}, {ib,nt*3}, rgba, brush});
    return result::none;
}

float decode_srgb(float x)
{
    return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
}

glm::vec4 linear_stop(unsigned r, unsigned g, unsigned b, unsigned alpha, float extra_alpha)
{
    const float a = (alpha / 255.f) * extra_alpha;
    return {decode_srgb(r / 255.f)*a, decode_srgb(g / 255.f)*a, decode_srgb(b / 255.f)*a, a};
}

vg_gradient_t brush(const layer& src)
{
    vg_gradient_t g{};
    if (!src.stop_count) return g;
    g.type = ovg_colr_linear;
    g.count = src.stop_count;
    for (unsigned i = 0; i < g.count; ++i) {
        const auto color = src.stops[i].color;
        g.colors[i] = linear_stop(hb_color_get_red(color), hb_color_get_green(color),
            hb_color_get_blue(color), hb_color_get_alpha(color), 1.f);
        g.stops[i] = src.stops[i].offset;
    }
    return g;
}
} // namespace

glm::vec4 linear_premultiplied_stop(uint32_t color, float extra_alpha)
{
    return linear_stop(color & 0xffu, (color >> 8) & 0xffu, (color >> 16) & 0xffu, color >> 24, extra_alpha);
}

ovg_colr_result prepare_mesh(mesh& out, vg_alloc_cx* ac, const paint_graph& graph,
    const glm::dmat3& device_from_font, const ovg_colr_test_options* test)
{
    auto* memory = ac->alloc(tess_bytes, alignof(std::max_align_t));
    if (!memory) return result::reservation;
    struct release {
        vg_alloc_cx* ac; void* p;
        ~release() { ac->dealloc(p, tess_bytes); }
    } free_memory{ac, memory};
    tess_arena arena{static_cast<std::byte*>(memory), tess_bytes};
    unsigned flattened_total = 0;
    for (const auto& value : graph.layers) {
        flattened points(ac);
        if (!flatten(points, value, device_from_font * value.outline, max_points - flattened_total))
            return result::tessellation;
        flattened_total += static_cast<unsigned>(points.points.size());
        // Exhaust the real isolated allocator after an earlier layer has
        // succeeded, rather than short-circuiting the failure path.
        arena.capacity = test && test->fail_tess_layer == out.layers.size()+1 ? 1024 : tess_bytes;
        tess_mesh t;
        if (!tessellate_layer(t, arena, points, out)) return result::tessellation;

        const auto u = value.anchors[1] - value.anchors[0], v = value.anchors[2] - value.anchors[0];
        glm::dmat3 to_paint(1);
        if (value.stop_count) {
            const auto device_from_paint = device_from_font * value.paint;
            if (!invertible(device_from_paint)) return result::gradient;
            to_paint = glm::inverse(device_from_paint);
        }
        const auto sample_gradient = [&](glm::vec2 xy) {
            double sample = 0;
            if (value.stop_count) {
                const auto q = glm::dvec2(to_paint * glm::dvec3(xy,1));
                // t is affine in device xy, so triangle interpolation yields
                // the same value as an inverse-transpose gradient per pixel.
                // PAD is done only after interpolation, by the fragment shader.
                sample = cross(q-value.anchors[0], v)/cross(u,v);
            }
            return sample;
        };
        if (const auto r = append_layer(out, t, value.rgba, brush(value), sample_gradient); r != result::none)
            return r;
    }
    return result::none;
}

ovg_colr_result prepare_text_gradient_mesh(mesh& out, text_mesh_workspace& workspace,
    std::span<const float> packed_path, const glm::dmat3& device_from_glyph,
    const glm::dvec3& t_from_device, const vg_gradient_t& brush)
{
    const auto clear = [&] { out.vertices.clear(); out.indices.clear(); out.layers.clear(); };
    clear();
    if (packed_path.empty()) return result::none;
    if (packed_path.size() > 5 * max_text_commands) return result::limit;
    if (device_from_glyph[0].z != 0 || device_from_glyph[1].z != 0 || device_from_glyph[2].z != 1 ||
        !invertible(device_from_glyph)) return result::tessellation;
    if (brush.count < 2 || brush.count > MAX_STOPS) return result::stops;
    if (!std::isfinite(t_from_device.x) || !std::isfinite(t_from_device.y) || !std::isfinite(t_from_device.z))
        return result::gradient;

    try {
        flattened points(workspace.arena.get_allocator());
        if (const auto r = flatten_text(points, packed_path, device_from_glyph); r != result::none) return r;

        constexpr size_t arena_count = tess_bytes / sizeof(std::max_align_t);
        if (workspace.arena.size() < arena_count) workspace.arena.resize(arena_count);
        tess_arena arena{reinterpret_cast<std::byte*>(workspace.arena.data()), arena_count * sizeof(std::max_align_t)};
        tess_mesh t;
        if (!tessellate_layer(t, arena, points, out)) return result::tessellation;
        auto text_brush = brush;
        text_brush.type = ovg_colr_linear;
        const auto r = append_layer(out, t, 0xffffffffu, text_brush, [&](glm::vec2 xy) {
            // Interpolate the affine coordinate first; the shared shader applies PAD.
            return glm::dot(t_from_device, glm::dvec3(xy,1));
        });
        if (r != result::none) clear();
        return r;
    }
    catch (const std::bad_alloc&) {
        clear();
        return result::reservation;
    }
}
} // namespace ovg_colr
