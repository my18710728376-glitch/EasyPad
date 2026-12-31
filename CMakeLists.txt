cmake_minimum_required(VERSION 3.20)

project(EasyPad VERSION 2.9.0 LANGUAGES C CXX)

if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(EASYPAD_BUILD_APP "Build the ZufyUI desktop application" ON)
option(EASYPAD_BUILD_TESTS "Build core unit tests" ON)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/W4 /utf-8 /Zc:__cplusplus)
    add_link_options(/NODEFAULTLIB:OLDNAMES)
else()
    add_compile_options(-Wall -Wextra)
endif()

set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
set(YAML_CPP_INSTALL OFF CACHE BOOL "" FORCE)
set(YAML_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(thirdParty/yaml-cpp EXCLUDE_FROM_ALL)

add_library(md4c STATIC
    thirdParty/md4c/src/md4c.c
)
target_include_directories(md4c PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdParty/md4c/src
)

add_library(easypad_core STATIC
    src/core/TextUtils.cpp
    src/core/DiffService.cpp
    src/core/DocumentIO.cpp
    src/core/SessionStore.cpp
    src/core/JsonService.cpp
    src/core/YamlService.cpp
    src/core/MarkdownListService.cpp
    src/core/MarkdownObjectRanges.cpp
    src/core/MarkdownPreview.cpp
    src/core/MarkdownPreviewChunks.cpp
    src/core/MarkdownPreviewDocument.cpp
    src/core/MarkdownAssets.cpp
    src/core/PrintLayout.cpp
    src/core/MarkdownInsertService.cpp
    src/core/MathFormula.cpp
    src/core/MermaidChart.cpp
    src/core/MermaidFlowchart.cpp
    src/core/MermaidSequence.cpp
    src/core/MermaidValidation.cpp
    src/core/ScrollSync.cpp
    src/core/SyntaxHighlight.cpp
    src/core/FunctionListService.cpp
    src/core/ThemeConfig.cpp
    src/core/ExtensionRegistry.cpp
    src/core/ObservationMetrics.cpp
    src/core/HtmlExport.cpp
)
target_include_directories(easypad_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/thirdParty/nlohmann_json/single_include
)
target_link_libraries(easypad_core PUBLIC md4c yaml-cpp)

if(EASYPAD_BUILD_TESTS)
    enable_testing()
    add_executable(easypad_tests
        tests/test_main.cpp
        tests/test_text_utils.cpp
        tests/test_data_formats.cpp
        tests/test_syntax_theme.cpp
        tests/test_settings_session.cpp
        tests/test_markdown_preview.cpp
        tests/test_markdown_inline.cpp
        tests/test_markdown_editing.cpp
        tests/test_markdown_media.cpp
        tests/test_markdown_chunk.cpp
        tests/test_table.cpp
        tests/test_services.cpp
        src/app/BuiltinThemes.cpp
        src/app/ThemeSystem.cpp
    )
    target_include_directories(easypad_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/app
        ${CMAKE_CURRENT_SOURCE_DIR}/thirdParty/ZufyUI
        ${CMAKE_CURRENT_SOURCE_DIR}/thirdParty/Catch2/single_include
    )
    target_link_libraries(easypad_tests PRIVATE easypad_core advapi32)
    add_test(NAME easypad_tests COMMAND easypad_tests)
endif()

if(EASYPAD_BUILD_APP)
    add_subdirectory(src/app)
endif()

# 启动内存回归校验：通过 ctest 运行 tools/check-startup-memory.ps1。
# 需要可交互桌面环境，默认关闭，按需在本地或专用 CI 机器上启用。
option(EASYPAD_ENABLE_MEMORY_CHECK "Add startup memory regression test (interactive desktop)" OFF)
if(EASYPAD_BUILD_APP AND WIN32 AND EASYPAD_ENABLE_MEMORY_CHECK)
    enable_testing()
    add_test(NAME easypad_startup_memory
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/check-startup-memory.ps1"
            -Exe "$<TARGET_FILE:EasyPad>"
            -Baseline "${CMAKE_BINARY_DIR}/memory-baseline.json")
    set_tests_properties(easypad_startup_memory PROPERTIES TIMEOUT 90)
endif()
