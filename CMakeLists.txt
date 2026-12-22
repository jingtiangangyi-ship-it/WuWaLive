cmake_minimum_required(VERSION 3.24)
project(WuWaLiveDependencies LANGUAGES C CXX)
include(FetchContent)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}/source/dependencies/lib")
set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "")
set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "")
set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "")
FetchContent_Declare(zydis GIT_REPOSITORY https://github.com/zyantific/zydis.git
    GIT_TAG 1ba75aeefae37094c7be8eba07ff81d4fe0f1f20 GIT_SUBMODULES dependencies/zycore)
FetchContent_Declare(safetyhook GIT_REPOSITORY https://github.com/cursey/safetyhook.git
    GIT_TAG bb8857590f59c132f02e66c5c4ef28158732f21c)
FetchContent_MakeAvailable(zydis safetyhook)
file(COPY "${safetyhook_SOURCE_DIR}/include/" DESTINATION "${CMAKE_SOURCE_DIR}/source/dependencies/include")
