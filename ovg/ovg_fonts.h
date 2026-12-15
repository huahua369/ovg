#pragma once
/*
字体处理管理

2026/10/28 测量文本功能
2026/8/19 创建

*/
#ifdef __cplusplus 
#include <set>
#include <map>
#include <unordered_map>
#include <string>
#include <utility>
#include <functional>
#include <tuple>
#include <memory>
extern "C" {
#endif
	typedef struct hb_raster_image_t hb_raster_image_t;
	typedef struct hb_raster_paint_t hb_raster_paint_t;
	typedef struct hb_glyph_position_t hb_glyph_position_t;
	typedef struct hb_buffer_t hb_buffer_t;
	typedef struct hb_draw_funcs_t hb_draw_funcs_t;

	typedef struct _FcConfig FcConfig;
	typedef struct UBreakIterator UBreakIterator;
	typedef struct UBiDi UBiDi;

#ifdef __cplusplus 
}
#endif
#ifndef OVG_FONT_H
#define OVG_FONT_H
#endif // !OVG_FONT_H

enum class SubpixelLayout {
	NONE = 0,   // 未知 / 非标准 → 强制灰阶 AA
	RGB,         // 水平 R-G-B（默认，最常见）
	BGR,         // 水平 B-G-R（常见于部分笔记本/外接屏）
	VRGB,        // 垂直 R-G-B
	VBGR,        // 垂直 B-G-R
};

struct vg_font;
struct FontStyle;
struct ovg_color_tile;
struct ovg_color_tile_budget;
class usp_ac_cx;

// 纹理图像打包器接口
class packer_base
{
public:
	int width = 0, height = 0;
public:
	packer_base();
	virtual ~packer_base();
	virtual void init_target(int width, int height, int heuristic);
	virtual void clear();
	virtual size_t push_rect(glm::ivec4* rc, int n, size_t stride);
	virtual bool push_rect(const glm::ivec2& rc, glm::ivec2* pos);
};
// 创建空装箱对象
packer_base* new_packer(int width, int height);
void free_packer(packer_base* p);

class stb_packer;
struct raster_image_t;
#ifndef OVG_H
struct ovg_image_data :public vg_image_t {
	int format;			// 0 rgba, 1 bgra
	int stride;			// 像素宽度
	uint32_t* data;
	bool multiply;		// 是否预乘  
};
#endif
class image_cache_cx
{
public:
	std::vector<std::shared_ptr<stb_packer>> _packer;
	// Read-only views for rendering. Unsignalled writes through page aliases
	// (including retain and glyph entries) are not part of scoped atlas updates.
	std::vector<ovg_image_data*> _data;
	int width = 1024;					// 纹理宽高
	int height = 1024;
public:
	image_cache_cx();
	~image_cache_cx();
	// 重置大小，会清空原有内容
	void resize(int w, int h);
	// 装箱矩形并填充颜色
	glm::ivec2 fill_color(int w, int h, uint32_t color);
	// Reserve a rectangle and return a writable page; that page is ineligible
	// for incremental scoped uploads for the remainder of its lifetime.
	ovg_image_data* push_cache_size(const glm::ivec2& ss, glm::ivec2* pos, int linegap = 0);
	// 复制像素到装箱，从pos返回坐标
	ovg_image_data* push_cache_bitmap(hb_raster_image_t* img, glm::ivec2* pos, int linegap = 0);
	// 清空所有缓存
	void clear();
	// Retain the owning packer through a private render scope.
	std::shared_ptr<ovg_image_data> retain(vg_image_t*, std::shared_ptr<const uint64_t>* revision = nullptr) const;
private:
	friend class font_cache_cx;
	stb_packer* get_last_packer(bool isnew);
	stb_packer* reserve_cache_size(const glm::ivec2& ss, glm::ivec2* pos, int linegap);
	ovg_image_data* cache_glyph(const glm::ivec2& size, glm::ivec2& pos, int gutter,
		raster_image_t& src, const glm::ivec4& metrics, bool lcd, bool& colored);

};
struct glyph_atlas_entry {
	enum { RASTER, VECTOR } type = RASTER;
	int advance;			// 水平步进
	hb_font_t* font;
	vg_image_t* atlas_img;	// 指向字体 atlas 纹理
	glm::ivec4 uv_rect;		// (x, y, w, h) 在 atlas 中的像素区域
	glm::ivec2 offset;		// 字形偏移（bearing）x_bearing/y_bearing
	float* path_data;		// 路径数据，不同字号共用一份
	size_t path_size;
	int em_units = 1;
	bool has_color = false;
	bool colr = false; // Per shaped glyph, independent of atlas and outline availability.
};
struct path_builder {
	std::vector<float> data;
	float upem;
	float scale;        // 1.0 / upem，用于归一化或直接存原始 upem
	float pen_x = 0;    // 跟踪当前点，处理 close_path 时可能需要
	float pen_y = 0;
	void clear();
	void move_to(float x, float y);
	void line_to(float x, float y);
	void quad_to(float cx, float cy, float x, float y);
	void close();
};

struct vg_measure_text_key
{
	const font_familys_t* font = nullptr;
	int fontsize = 0;
	std::string text;

	bool operator<(const vg_measure_text_key& o) const
	{
		if (font != o.font) return std::less<const font_familys_t*>()(font, o.font);
		if (fontsize != o.fontsize) return fontsize < o.fontsize;
		return text < o.text;
	}
};

struct vg_measure_glyph_key
{
	const font_familys_t* font = nullptr;
	int fontsize = 0;
	uint32_t codepoint = 0;

	bool operator<(const vg_measure_glyph_key& o) const
	{
		if (font != o.font) return std::less<const font_familys_t*>()(font, o.font);
		if (fontsize != o.fontsize) return fontsize < o.fontsize;
		return codepoint < o.codepoint;
	}
};

class font_cache_cx
{
public:
	union glyph_key {
		struct {
			glm::u16vec2 k;
			uint32_t glyph_index;
		}s;
		uint64_t v;
	};
	std::map<std::string, std::vector<FontStyle*>> _familys;
	// 自定义加载的字体
	std::map<std::string, std::vector<FontStyle*>> _familys_name;
	// Live public lists are invalidated on an explicit, destructive cache reset.
	std::set<font_familys_t*> live_families;
	// key=[uint16字体id，uint16字号，uint32字形id]
	std::unordered_map<uint64_t, glyph_atlas_entry> glyph_cache;
	std::unordered_map<uint64_t, glyph_atlas_entry> _sub_glyph_cache;
	// 位图缓存
	image_cache_cx image_cache;
	std::shared_ptr<ovg_color_tile_budget> color_tile_budget;
	size_t color_tile_entry_limit = 1024;
	hb_raster_paint_t* (*create_color_paint)() = nullptr; // Internal failure-injection seam.
	std::shared_ptr<ovg_color_tile> get_color_tile(hb_font_t* font, uint32_t glyph, int fontsize);
	path_builder temp_path;
	hb_draw_funcs_t* funcs = 0;
	FcConfig* cfg = 0;
	// 内存分配器
	vg_alloc_cx* ac = 0;
	uint32_t next_font_id = 1;
	int max_raster_size = 256;
	int min_subpixel = 0;
	int references = 1;
	uint64_t glyph_generation = 0; // increment before invalidating borrowed glyph/atlas entries

	// Text measurement caches (shared with the UI layer).  Keyed by font set,
	// pixel size and text/codepoint so they remain valid while the UI font is
	// unchanged.  Bounded by the same limits the UI used to apply.
	std::map<vg_measure_text_key, float> text_width_cache;
	std::map<vg_measure_glyph_key, float> glyph_advance_cache;
	std::map<std::pair<const font_familys_t*, int>, vg_font_metrics_t> font_metrics_cache;
public:
	font_cache_cx();
	~font_cache_cx();
	void set_alloc_ptr(vg_alloc_cx* p);
	void get_sys_family();
	void clear_sys();
	void clear_load();
	font_family_t* get_font(const char* family, const char* style, int weight, int slant);
	void forget_family(const font_familys_t* family);
	// name自定义名称，可空。给出 name 时同时注册到 _familys_name[name]，
	// new_font_family 无需 get_sys_family() 刷新即可按该名称找到。
	bool load_font_from_path(const char* path, const char* name);
	bool add_font_dir(const char* dir);
	// 从内存注册字体；缓冲内容会被立即拷贝，调用后即可释放。name 为注册的
	// 字体族键（可空：用字体文件内部族名）。
	bool load_font_from_memory(unsigned char* fontBuffer, long fontBufferByteSize, const char* name);
	// load_font_from_memory 的实现体：从内存建立 hb_font 并登记到 _familys_name。
	bool register_font_memory(unsigned char* fontBuffer, long fontBufferByteSize, const char* name);
	const char* weight_to_string(int w);
	const char* slant_to_string(int s);
	glyph_atlas_entry* get_cache_lookup_glyph(hb_font_t* font, uint32_t glyph_id, int fontsize);
private:
	std::map<std::pair<std::string, int>, FontStyle*> system_faces;
	// Key by monotonic face ID rather than the address of a face.
	std::map<std::tuple<uint32_t, int, int>, FontStyle*> variants;
	bool load_face(FontStyle* face);
	FontStyle* resolve_face(const char* family, const char* style, int weight, int slant);
	FontStyle* materialize(FontStyle* base, int weight, int slant);
	void clear_variants();
	void clear_glyphs_and_measurements();
	std::map<std::pair<uint32_t, uint32_t>, std::shared_ptr<ovg_color_tile>> color_tiles;
};
 

struct vg_glyph_info_t {
	uint32_t  glyph_id;
	uint32_t  cluster = 0;   // UTF-16 logical index this glyph was shaped from
	float     x_offset;
	float     y_offset;
	float     x_advance;
	float     y_advance;
	// 指向缓存条目（位图或矢量）
	glyph_atlas_entry* cache_entry;
};

struct vg_text_extents_t {
	float width;
	float height;
	float x_advance;
	float y_advance;
	float x_bearing;
	float y_bearing;
};
struct ovg_colr_test_options;
struct glyph_draw_cmd {
	enum { RASTER, VECTOR, COLOR_TILE, MISSING_COLOR, COLR_CANDIDATE } type;
	glyph_atlas_entry* entry;
	glm::vec2         pos;      // 字形位置（已加 pen offset）
	glm::vec2         size;     // 像素尺寸
	glm::vec4         uv_rect;  // 归一化 UV
	uint32_t          color;

	int fontsize = 18;
	std::shared_ptr<ovg_color_tile> color_tile;
	uint32_t gid = 0;
	uint8_t colr_profile = 0;
};

glyph_draw_cmd glyph_atlas_draw(glyph_atlas_entry*, float x, float y, uint32_t color, int fontsize);
std::shared_ptr<ovg_image_data> retain_glyph_atlas(const glyph_atlas_entry&, std::shared_ptr<const uint64_t>* revision = nullptr);

struct text_draw_list {
	std::vector<glyph_draw_cmd> cmds;
	vg_text_extents_t           extents;
	int fontsize = 18;
	bool has_color = false;	// 彩色启用
	bool has_color_fallback = false;
	font_cache_cx* candidate_cache = nullptr;
	void clear();
	void push_vector(glyph_atlas_entry* e, float x, float y, uint32_t c);
};

struct text_segment_t {
	int u16_start;
	int u16_len;
	int direction;
	int line_idx;
};

struct shaped_segment_t {
	std::vector<vg_glyph_info_t> glyphs;  // 相对 x=0 的局部坐标
	int width_px;								// 像素宽度 
	int dir;
	int u16_start = 0;                       // absolute UTF-16 index of this segment's first code unit
	int u16_len = 0;                         // UTF-16 code units covered by this segment
	bool new_line = false;
};
struct layout_options {
	std::string _locale;				// 中文传"zh_CN"，英文传 "en 
	uint8_t para_dir = 0;				// 段落方向，0=UBIDI_DEFAULT_LTR, 1=UBIDI_DEFAULT_RTL
	float max_width = 0.0f;
	bool enable_bidi = true;
};

class vg_text_run_cx
{
public:
	enum render_mode { RASTER_FIRST, VECTOR_ONLY, COLOR_BODY, CPU_RGBA };

private:
	const font_familys_t* _ffs = nullptr;
	int                   _fontsize = 16;
	std::u16string _utf16;

	// 当前 shaping 结果
	hb_buffer_t* _buf = nullptr;
	vg_text_extents_t     _extents = {};
	std::vector<vg_glyph_info_t> _glyphs;
	uint32_t              _glyph_count = 0;
	// 缓存引用
	font_cache_cx* _cache = nullptr;

	// 多 run 支持（不同 font fallback） 
	std::vector<glm::uvec3> visual_runs;

	UBiDi* _bidi = 0;
	UBreakIterator* _line_brk = 0;
	int current_word_wrap = 0;
	layout_options _layout = {};
	// 布局用
	std::vector<shaped_segment_t> _shaped;
	std::vector<glm::ivec2> _indexs;
public:
	text_draw_list drawable;
	text_style_t _st = {};
	text_box_rt _box = {};
	text_st_t _tt = {};
public:
	vg_text_run_cx();
	~vg_text_run_cx();
	void clear();
	// 设置文本（UTF-8），触发重新 shape
	void set_text(const void* str8, size_t len = -1);
	// max_width>0 时启用换行，enable_bidi 启用双向文本，para_dir=0/1=LTR/RTL
	void set_layout_mode(const text_box_rt* box, float max_width, bool enable_bidi, uint8_t para_dir = 0, const char* locale = nullptr);

	// 设置字体集（多 family fallback）
	void set_font_families(const font_familys_t* ffs, int fontsize);

	// 执行 shape + 缓存 lookup（内部调 set_text/set_font 后自动调）
	void shape();

	// Fill out_byte_x[b] with the shaped visual x for UTF-8 byte boundary b
	// (b in [0, text_len]); returns the shaped line width. Call after shape().
	float fill_caret_x(const char* text8, int len, float* out_byte_x) const;

	// 清除所有缓存引用（字体变了时调用，不释放 atlas 数据）
	void clear_glyphs();

	void populate_draw_list(text_draw_list& list, float origin_x, float origin_y, uint32_t color, render_mode m,
		bool colr_enabled = false, const ovg_colr_test_options* colr_test = nullptr);
	void visit_ink(float baseline_x, float baseline_y, vg_text_ink_fn emit, void* user) const;
	// 访问结果
	const vg_text_extents_t& extents() const { return _extents; }
	//const std::vector<vg_glyph_info_t>& glyphs() const { return _glyphs; }
	uint32_t glyph_count() const { return _glyph_count; }

private:
	void free_buffer();
	void shape_segment(int u16_start, int u16_len, int dir, hb_font_t* font, int fontsize, shaped_segment_t& out);
};

class text_run_dst_cx
{
public:
	text_style_t _st = {};
	text_box_rt _box = {};
	layout_options _layout = {};
	std::u16string _utf16;
	hb_buffer_t* _buf = nullptr;
	UBiDi* _bidi = 0;
	UBreakIterator* _line_brk = 0;
	int current_word_wrap = 0;
	font_cache_cx* _cache = nullptr;
	std::vector<vg_glyph_info_t> _glyphs;
	std::vector<glm::uvec3> visual_runs;
	std::vector<shaped_segment_t> _shaped;
	std::vector<glm::ivec2> _indexs;
public:
	text_run_dst_cx();
	~text_run_dst_cx();

	void set_layout_mode(const text_style_t* ts, const text_box_rt* box, bool enable_bidi, uint8_t para_dir = 0, const char* locale = nullptr);
	void text_shape(text_st_t* pt);
private:

	void text_shape_segment(int u16_start, int u16_len, int  dir0, hb_font_t* font, int fontsize, shaped_segment_t& out);
};

vg_text_run_cx* new_text_run(vg_text_run_cx* ptr, text_st_t* p, text_style_t* ts, text_box_rt* box);
void free_text_run(vg_text_run_cx* ptr);
bool write_png_bgra(const char* path, const uint8_t* bgra, int w, int h);
