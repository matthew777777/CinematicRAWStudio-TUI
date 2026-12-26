cmake_minimum_required(VERSION 3.20)
project(CinematicRAWStudioTUI VERSION 0.2.0 LANGUAGES CXX)

option(CRAW_BUILD_TESTS "Build development tests" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
if(MSVC)
    # Sources are UTF-8 (codec names, decoder sources built here); without
    # this MSVC reads them in the ANSI code page and mojibakes those strings.
    # Directory-wide so the tests' expected strings get the same encoding.
    add_compile_options(/utf-8)
endif()

set(CRAW_DECODER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../CinematicRAWStudio-Decoder"
    CACHE PATH "CinematicRAWStudio-Decoder checkout")

include(FetchContent)
FetchContent_Declare(ftxui
    URL https://github.com/ArthurSonzogni/FTXUI/archive/refs/tags/v6.1.9.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(FTXUI_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(FTXUI_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(ftxui)

find_package(Threads REQUIRED)
add_library(craw_develop STATIC
    ${CRAW_DECODER_DIR}/src/Decoder.cpp
    ${CRAW_DECODER_DIR}/src/Dense.cpp
    ${CRAW_DECODER_DIR}/src/Reader.cpp
    ${CRAW_DECODER_DIR}/tools/common/Clip.cpp
    src/Develop.cpp
    src/Export.cpp
    src/ClipSummary.cpp
    src/Grade.cpp
    src/Graphics.cpp
    src/Lite.cpp
    src/Thumbnail.cpp)
target_include_directories(craw_develop PUBLIC src ${CRAW_DECODER_DIR}/include ${CRAW_DECODER_DIR}/tools)
target_link_libraries(craw_develop PUBLIC Threads::Threads)
if(MSVC)
    target_compile_options(craw_develop PRIVATE /W4)
    target_compile_definitions(craw_develop PUBLIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(craw_develop PRIVATE -Wall -Wextra)
endif()

add_executable(craw-tui src/main.cpp src/Tui.cpp)
target_compile_definitions(craw-tui PRIVATE CRAW_TUI_VERSION="${PROJECT_VERSION}")
target_link_libraries(craw-tui PRIVATE craw_develop ftxui::screen ftxui::dom ftxui::component)

if(CRAW_BUILD_TESTS)
    enable_testing()
    add_executable(develop_tests tests/DevelopTests.cpp)
    target_link_libraries(develop_tests PRIVATE craw_develop)
    add_test(NAME develop COMMAND develop_tests)
    add_executable(compact_tests tests/CompactTests.cpp)
    target_link_libraries(compact_tests PRIVATE craw_develop)
    target_include_directories(compact_tests PRIVATE ${CRAW_DECODER_DIR}/src)
    target_compile_definitions(compact_tests PRIVATE
        CRAW_VECTORS_DIR="${CRAW_DECODER_DIR}/../CinematicRAWStudio-Spec/vectors")
    add_test(NAME compact COMMAND compact_tests)
    add_executable(dcg14_tests tests/Dcg14Tests.cpp)
    target_link_libraries(dcg14_tests PRIVATE craw_develop)
    target_include_directories(dcg14_tests PRIVATE ${CRAW_DECODER_DIR}/src)
    target_compile_definitions(dcg14_tests PRIVATE CRAW_VECTORS_DIR="${CRAW_DECODER_DIR}/../CinematicRAWStudio-Spec/vectors")
    add_test(NAME dcg14 COMMAND dcg14_tests)
    add_executable(live_vl_tests tests/LiveVlTests.cpp)
    target_link_libraries(live_vl_tests PRIVATE craw_develop)
    target_include_directories(live_vl_tests PRIVATE ${CRAW_DECODER_DIR}/src)
    target_compile_definitions(live_vl_tests PRIVATE CRAW_VECTORS_DIR="${CRAW_DECODER_DIR}/../CinematicRAWStudio-Spec/vectors")
    add_test(NAME live_vl COMMAND live_vl_tests)
    add_executable(lite_tests tests/LiteTests.cpp)
    target_link_libraries(lite_tests PRIVATE craw_develop)
    target_compile_definitions(lite_tests PRIVATE LITE_TAKE="${CRAW_DECODER_DIR}/tests/data/lite.craw")
    add_test(NAME lite COMMAND lite_tests)
    set_tests_properties(lite PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(export_tests tests/ExportTests.cpp)
    target_link_libraries(export_tests PRIVATE craw_develop)
    add_test(NAME export COMMAND export_tests)
    add_executable(feature_tests tests/FeatureTests.cpp)
    target_link_libraries(feature_tests PRIVATE craw_develop)
    add_test(NAME features COMMAND feature_tests)
endif()

install(TARGETS craw-tui)
