# CMakeList.txt: 顶层 CMake 项目文件，在此处执行全局配置
# 并包含子项目。

cmake_minimum_required(VERSION 3.16)

# 如果支持，请为 MSVC 编译器启用热重载。
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<IF:$<AND:$<C_COMPILER_ID:MSVC>,$<CXX_COMPILER_ID:MSVC>>,$<$<CONFIG:Debug,RelWithDebInfo>:EditAndContinue>,$<$<CONFIG:Debug,RelWithDebInfo>:ProgramDatabase>>")
endif()

project(ovg VERSION 1.0.0 LANGUAGES C CXX)

option(OVG_ENABLE_SAMPLE "Enable Sample Compile" OFF)
option(OVG_ENABLE_SDL3_GPURenderer "Enable Default SDL3 GPURenderer" ON)

# 独立构建时才把产物写到本仓的 out/bin 并固定 MSVC 运行时;作为子目录被
# 其他工程引入时,输出目录与运行时库由宿主决定,避免污染宿主构建。
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(platform_dir x64)
    else()
        set(platform_dir x86)
    endif()
    if(CMAKE_BUILD_TYPE MATCHES "Debug")
        set(platform_dir "${platform_dir}d")
    endif()
    set(EXECUTABLE_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/out/bin/${platform_dir})
    set(LIBRARY_OUTPUT_PATH ${EXECUTABLE_OUTPUT_PATH})
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    LINK_DIRECTORIES(${EXECUTABLE_OUTPUT_PATH})
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# ---- 查找 lib ----
# SDL3 只在编译自带 GPU 渲染器或示例时才需要;纯记录/度量消费方不应被
# 强制依赖 SDL3(例如宿主的 core-only 无头构建)。
if(OVG_ENABLE_SDL3_GPURenderer OR OVG_ENABLE_SAMPLE)
    find_package(SDL3 REQUIRED)
endif()
find_package(harfbuzz CONFIG REQUIRED)
find_package(Fontconfig REQUIRED)
find_package(PkgConfig REQUIRED)
find_package(glm CONFIG REQUIRED)

# 包含子项目。
add_subdirectory(ovg)
if(OVG_ENABLE_SAMPLE)
    add_subdirectory(sample)
endif()

# ---- 安装与导出 ----
# 独立发布包:与宿主共用同一安装前缀时本段同样生效,ovg 出现在
# <prefix>/lib/cmake/ovg,消费方 find_package(ovg) 后链接 ovg::ovg。
install(TARGETS libovg EXPORT ovgTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

file(GLOB OVG_PUBLIC_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/ovg/*.h")
install(FILES ${OVG_PUBLIC_HEADERS} DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(FILES LICENSE.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/ovg)

install(EXPORT ovgTargets FILE ovgTargets.cmake NAMESPACE ovg:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ovg)

configure_package_config_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/ovgConfig.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/ovgConfig.cmake INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ovg)

write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/ovgConfigVersion.cmake VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)

install(FILES ${CMAKE_CURRENT_BINARY_DIR}/ovgConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/ovgConfigVersion.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ovg)
