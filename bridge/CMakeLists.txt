cmake_minimum_required(VERSION 3.21)
project(HOI4EventPrankBridge LANGUAGES C CXX)

get_filename_component(PRANK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
add_library(prank_override STATIC src/override_engine.cpp)
target_include_directories(prank_override PUBLIC src "${PRANK_ROOT}")
target_compile_features(prank_override PUBLIC cxx_std_17)
set_target_properties(prank_override PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)

if(WIN32)
    add_library(prank_ipc STATIC src/ipc_server.cpp)
    target_link_libraries(prank_ipc PUBLIC prank_override PRIVATE ws2_32)
    target_include_directories(prank_ipc SYSTEM PUBLIC "${PRANK_ROOT}/third_party")
    target_compile_definitions(prank_ipc PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
    set_target_properties(prank_ipc PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)

    if(NOT MINGW OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "The native version proxy requires x64 MinGW-w64")
    endif()
    enable_language(ASM)
    set(minhook "${PRANK_ROOT}/third_party/minhook")
    add_library(prank_minhook STATIC "${minhook}/src/buffer.c" "${minhook}/src/hook.c"
        "${minhook}/src/trampoline.c" "${minhook}/src/hde/hde64.c")
    target_include_directories(prank_minhook PUBLIC "${minhook}/include")
    add_library(prank_scanner STATIC src/rtti_scanner.cpp)
    target_link_libraries(prank_scanner PUBLIC prank_override)
    target_compile_definitions(prank_scanner PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
    set_target_properties(prank_scanner PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)

    add_library(prank_version SHARED src/version.def src/version_proxy.cpp src/version_exports.S
        src/hoi4_hooks.cpp)
    target_link_libraries(prank_version PRIVATE prank_ipc prank_scanner prank_minhook user32)
    target_link_options(prank_version PRIVATE -static -static-libgcc -static-libstdc++)
    set_target_properties(prank_version PROPERTIES PREFIX "" OUTPUT_NAME "version"
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
endif()

if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
    if(BUILD_TESTING)
        add_subdirectory("${PRANK_ROOT}/tests" "${CMAKE_CURRENT_BINARY_DIR}/tests")
    endif()
endif()
