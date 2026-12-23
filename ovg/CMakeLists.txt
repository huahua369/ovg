FILE(GLOB_RECURSE TESS2_SRC
  tess2/src/*.c
)
set(OVG_SOURCES
    ovg.cpp
    ${TESS2_SRC}
    ovg_fonts.cpp
    ovg_colr_collect.cpp
    ovg_colr_mesh.cpp
)

if(OVG_ENABLE_SDL3_GPURenderer)
list(APPEND OVG_SOURCES ovg_renderer_sdl3.cpp)
endif()

find_package(harfbuzz CONFIG REQUIRED)
find_package(Fontconfig REQUIRED)
pkg_check_modules(HARFBUZZ_RASTER REQUIRED IMPORTED_TARGET harfbuzz-raster)

add_library(libovg STATIC ${OVG_SOURCES})
add_library(ovg::ovg ALIAS libovg)
set_target_properties(libovg PROPERTIES EXPORT_NAME ovg)

target_compile_features(libovg PUBLIC cxx_std_23)
target_include_directories(libovg PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(libovg PUBLIC glm::glm-header-only harfbuzz::harfbuzz PkgConfig::HARFBUZZ_RASTER Fontconfig::Fontconfig)

if(OVG_ENABLE_SDL3_GPURenderer)
    target_link_libraries(libovg PUBLIC SDL3::SDL3)
endif()

# 公共头含 UTF-8 中文注释:MSVC 消费者需要 /utf-8 才能不依赖代码页正确解析,
# 因此由本目标 PUBLIC 传递;其他编译器只在本目标源码上启用输入字符集转换。
if(MSVC)
    target_compile_options(libovg PUBLIC /utf-8)
else()
    target_compile_options(libovg PRIVATE -finput-charset=UTF-8)
endif()

target_include_directories(libovg PRIVATE "tess2/include")
