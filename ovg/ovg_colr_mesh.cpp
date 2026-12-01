#include "ovg_colr_mesh.h"
#include "ovg_colr_gradient.h"
#include <tesselator.h>
#include <algorithm>
#include <csetjmp>
#include <cmath>
#include <cstring>

namespace ovg_colr {
namespace {
using result = ovg_colr_result;
constexpr unsigned max_points = 8192, max_indices = 3 * 16384;
constexpr size_t tess_bytes = 512 * 1024;

struct flattened {
    vg_vector<glm::vec2> points;
    vg_vector<unsigned> ends;
    unsigned start = 0;
    explicit flattened(vg_alloc_cx* ac) : points(ac), ends(ac) {}

    bool add(glm::dvec2 p, unsigned budget) {
        if (!(std::abs(p.x) <= TESS_MAX_VALID_INPUT_VALUE && std::abs(p.y) <= TESS_MAX_VALID_INPUT_VALUE))
            return false;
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
    constexpr auto align = alignof(std::max_align_t);
    const size_t offset = (a.used + sizeof(size_t) + align - 1) & ~(align - 1);
    if (offset > a.capacity || size > a.capacity - offset) std::longjmp(a.on_exhaustion, 1);
    std::byte* p = a.base + offset;
    const size_t length = size;
    std::memcpy(p - sizeof(length), &length, sizeof(length));
    a.used = offset + length;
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

float decode_srgb(float x)
{
    return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
}

vg_gradient_t brush(const layer& src)
{
    vg_gradient_t g{};
    if (!src.stop_count) return g;
    g.type = ovg_colr_linear;
    g.count = src.stop_count;
    for (unsigned i = 0; i < g.count; ++i) {
        const auto color = src.stops[i].color;
        const float a = hb_color_get_alpha(color) / 255.f;
        g.colors[i] = {decode_srgb(hb_color_get_red(color)/255.f)*a,
            decode_srgb(hb_color_get_green(color)/255.f)*a, decode_srgb(hb_color_get_blue(color)/255.f)*a, a};
        g.stops[i] = src.stops[i].offset;
    }
    return g;
}
} // namespace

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
        auto* t = tessellate(arena, points.points.data(), points.ends.data(), points.ends.size());
        if (!t) return result::tessellation;
        const int nv = tessGetVertexCount(t), nt = tessGetElementCount(t);
        const auto* p = tessGetVertices(t);
        const auto* triangles = tessGetElements(t);
        if (!p || !triangles || nv <= 0 || nt <= 0 || nv > max_points - out.vertices.size() ||
            nt > (max_indices - out.indices.size()) / 3) return result::tessellation;

        const auto u = value.anchors[1] - value.anchors[0], v = value.anchors[2] - value.anchors[0];
        glm::dmat3 to_paint(1);
        if (value.stop_count) {
            const auto device_from_paint = device_from_font * value.paint;
            if (!invertible(device_from_paint)) return result::gradient;
            to_paint = glm::inverse(device_from_paint);
        }
        const auto vb = static_cast<int>(out.vertices.size()), ib = static_cast<int>(out.indices.size());
        for (int i = 0; i < nv; ++i) {
            const glm::vec2 xy(p[2*i],p[2*i+1]);
            double sample = 0;
            if (value.stop_count) {
                const auto q = glm::dvec2(to_paint * glm::dvec3(xy,1));
                // t is affine in device xy, so triangle interpolation yields
                // the same value as an inverse-transpose gradient per pixel.
                // PAD is done only after interpolation, by the fragment shader.
                sample = cross(q-value.anchors[0], v)/cross(u,v);
                if (!(std::abs(sample) <= 1e8)) return result::gradient;
            }
            out.vertices.push_back({xy, {static_cast<float>(sample),0}, value.rgba});
        }
        for (int i = 0; i < nt*3; ++i) {
            if (triangles[i] < 0 || triangles[i] >= nv) return result::tessellation;
            out.indices.push_back(static_cast<uint32_t>(triangles[i]));
        }
        out.layers.push_back({{vb,nv}, {ib,nt*3}, value.rgba, brush(value)});
    }
    return result::none;
}
} // namespace ovg_colr
