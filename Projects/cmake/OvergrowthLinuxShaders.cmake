# OG-O compiles Vulkan programs at runtime through glslang's C interface.
# Keep its ABI in step with Libraries/glslang-1.4.350/include. Build separately
# so glslang's project-wide options don't change the rest of the engine.
include(ExternalProject)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

option(BUILD_LINUX_GLSLANG "Build the Vulkan shader compiler beside the Linux executable" ON)
set(OVERGROWTH_GLSLANG_SOURCE_DIR "" CACHE PATH "Optional local glslang 16.2.0 tree")

if(BUILD_LINUX_GLSLANG)
    if(CMAKE_VERSION VERSION_LESS 3.22.1)
        message(FATAL_ERROR "glslang 16.2 needs CMake 3.22.1. Use -DBUILD_LINUX_GLSLANG=OFF to provide it yourself.")
    endif()
    if(OVERGROWTH_GLSLANG_SOURCE_DIR)
        set(_glslang_source SOURCE_DIR "${OVERGROWTH_GLSLANG_SOURCE_DIR}" DOWNLOAD_COMMAND "")
    else()
        set(_glslang_source
            URL "https://codeload.github.com/KhronosGroup/glslang/tar.gz/refs/tags/16.2.0"
            URL_HASH SHA256=01985335785c97906a91afe3cb5ee015997696181ec6c125bab5555602ba08e2)
    endif()
    # The executable already looks for shared libraries under $ORIGIN/lib64.
    set(_glslang_libdir "${CMAKE_BINARY_DIR}/${LIB_SUFFIX}")
    ExternalProject_Add(overgrowth_glslang
        ${_glslang_source}
        PREFIX "${CMAKE_BINARY_DIR}/glslang"
        CMAKE_ARGS
            -DCMAKE_BUILD_TYPE=Release
            -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
            -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
            -DCMAKE_LIBRARY_OUTPUT_DIRECTORY=${_glslang_libdir}
            -DBUILD_SHARED_LIBS=ON
            -DENABLE_GLSLANG_BINARIES=OFF
            -DENABLE_OPT=OFF
            -DENABLE_HLSL=OFF
            -DGLSLANG_TESTS=OFF
            -DGLSLANG_ENABLE_INSTALL=OFF
        BUILD_BYPRODUCTS "${_glslang_libdir}/libglslang.so"
                         "${_glslang_libdir}/libglslang-default-resource-limits.so"
        INSTALL_COMMAND "")
    add_dependencies(Overgrowth overgrowth_glslang)
endif()
