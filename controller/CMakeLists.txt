cmake_minimum_required(VERSION 3.21)

project(HOI4EventPrankController VERSION 1.0.0 LANGUAGES CXX)
if(NOT WIN32)
    message(FATAL_ERROR "HOI4EventPrankController requires a Windows target")
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)
find_program(NODE_EXECUTABLE NAMES node REQUIRED)
get_filename_component(PRANK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(PRANK_EMBEDDED "${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_webui.hpp")
add_custom_command(
    OUTPUT "${PRANK_EMBEDDED}"
    COMMAND "${NODE_EXECUTABLE}" "${PRANK_ROOT}/scripts/embed_webui.mjs" --output "${PRANK_EMBEDDED}"
    DEPENDS "${PRANK_ROOT}/scripts/embed_webui.mjs"
            "${PRANK_ROOT}/webui/index.html" "${PRANK_ROOT}/webui/style.css"
            "${PRANK_ROOT}/webui/app.js" "${PRANK_ROOT}/webui/qrcode.js"
            "${PRANK_ROOT}/presets/demo_pranks.json"
    VERBATIM
)

add_library(prank_localisation STATIC src/loc_scanner.cpp src/event_graph.cpp)
target_include_directories(prank_localisation PUBLIC src)
target_compile_features(prank_localisation PUBLIC cxx_std_17)

add_executable(HOI4EventPrank src/main.cpp src/http_server.cpp src/upcoming.cpp src/steam_installer.cpp "${PRANK_EMBEDDED}")
target_include_directories(HOI4EventPrank PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_include_directories(HOI4EventPrank SYSTEM PRIVATE "${PRANK_ROOT}/third_party")
target_link_libraries(HOI4EventPrank PRIVATE prank_localisation ws2_32 shlwapi ole32 shell32 advapi32
                                             iphlpapi bcrypt user32 gdi32 uuid crypt32)
target_compile_definitions(HOI4EventPrank PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _WIN32_WINNT=0x0A00)
if(MINGW)
    target_link_options(HOI4EventPrank PRIVATE -static -static-libgcc -static-libstdc++ -municode)
elseif(MSVC)
    set_property(TARGET prank_localisation HOI4EventPrank PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_compile_options(HOI4EventPrank PRIVATE /utf-8 /bigobj)
endif()

if(BUILD_TESTING)
    foreach(test IN ITEMS test_loc_scanner test_event_graph)
        add_executable(${test} "${PRANK_ROOT}/tests/${test}.cpp")
        target_link_libraries(${test} PRIVATE prank_localisation)
        set_target_properties(${test} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tests")
        if(MINGW)
            target_link_options(${test} PRIVATE -static -static-libgcc -static-libstdc++)
        elseif(MSVC)
            set_property(TARGET ${test} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        endif()
    endforeach()
    add_test(NAME prank_localisation COMMAND test_loc_scanner)
    add_test(NAME prank_event_graph COMMAND test_event_graph)
    add_executable(test_steam_installer "${PRANK_ROOT}/tests/test_steam_installer.cpp" src/steam_installer.cpp)
    target_include_directories(test_steam_installer PRIVATE src)
    target_compile_definitions(test_steam_installer PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _WIN32_WINNT=0x0A00)
    target_link_libraries(test_steam_installer PRIVATE ole32 shell32 advapi32 bcrypt uuid)
    if(MINGW)
        target_link_options(test_steam_installer PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    add_test(NAME prank_steam_installer COMMAND test_steam_installer)
    add_test(NAME prank_controller_http COMMAND "${NODE_EXECUTABLE}" "${PRANK_ROOT}/tests/test_controller.mjs"
                                                       "$<TARGET_FILE:HOI4EventPrank>")
    set_tests_properties(prank_controller_http PROPERTIES TIMEOUT 45)
endif()
