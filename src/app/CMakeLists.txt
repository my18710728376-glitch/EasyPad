file(GLOB SCINTILLA_SOURCES
    ${PROJECT_SOURCE_DIR}/thirdParty/Scintilla/src/*.cxx
)
list(APPEND SCINTILLA_SOURCES
    ${PROJECT_SOURCE_DIR}/thirdParty/Scintilla/win32/ScintillaWin.cxx
    ${PROJECT_SOURCE_DIR}/thirdParty/Scintilla/win32/PlatWin.cxx
    ${PROJECT_SOURCE_DIR}/thirdParty/Scintilla/win32/SurfaceGDI.cxx
    ${PROJECT_SOURCE_DIR}/thirdParty/Scintilla/win32/SurfaceD2D.cxx
    ${PROJECT_SOURCE_DIR}/thirdParty/Scintilla/win32/ListBox.cxx
    ${PROJECT_SOURCE_DIR}/thirdParty/Scintilla/win32/HanjaDic.cxx
)

file(GLOB LEXILLA_SOURCES
    ${PROJECT_SOURCE_DIR}/thirdParty/Lexilla/src/*.cxx
    ${PROJECT_SOURCE_DIR}/thirdParty/Lexilla/lexlib/*.cxx
    ${PROJECT_SOURCE_DIR}/thirdParty/Lexilla/lexers/Lex*.cxx
)

add_executable(EasyPad WIN32
    main.cpp
    App.cpp
    AppLayout.cpp
    AppDocuments.cpp
    AppTabs.cpp
    AppStatus.cpp
    AppMarkdown.cpp
    AppMarkdownPreview.cpp
    AppMarkdownEdit.cpp
    AppSettings.cpp
    AppSidebar.cpp
    AppCommands.cpp
    MathTypesetter.cpp
    MermaidDiagramRenderer.cpp
    AppFonts.cpp
    EditorHost.cpp
    EditorThemes.cpp
    BuiltinThemes.cpp
    ThemeSystem.cpp
    UiTheme.cpp
    UiDialogs.cpp
    UiMessageBox.cpp
    DiffWindow.cpp
    ViewModeToggle.cpp
    PrintService.cpp
    app.rc
    ${SCINTILLA_SOURCES}
    ${LEXILLA_SOURCES}
)

target_include_directories(EasyPad PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/thirdParty/ZufyUI
    ${PROJECT_SOURCE_DIR}/thirdParty/Scintilla/include
    ${PROJECT_SOURCE_DIR}/thirdParty/Scintilla/src
    ${PROJECT_SOURCE_DIR}/thirdParty/Lexilla/include
    ${PROJECT_SOURCE_DIR}/thirdParty/Lexilla/src
    ${PROJECT_SOURCE_DIR}/thirdParty/Lexilla/lexlib
)

target_compile_definitions(EasyPad PRIVATE
    UNICODE
    _UNICODE
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    _CRT_SECURE_NO_WARNINGS
)

target_compile_options(EasyPad PRIVATE
    /bigobj
    /utf-8
    /permissive-
    /Zc:__cplusplus
)

target_link_libraries(EasyPad PRIVATE
    easypad_core
    user32
    uxtheme
    gdi32
    gdiplus
    winspool
    comdlg32
    advapi32
    shell32
    ole32
    oleaut32
    uuid
    odbccp32
    comctl32
    imm32
    winmm
    d2d1
    dwrite
    dwmapi
    d3d11
    dxgi
    dcomp
    dxguid
    shlwapi
    winhttp
    windowscodecs
    uiautomationcore
    windowsapp
    propsys
    version
)

target_link_options(EasyPad PRIVATE
    /NODEFAULTLIB:OLDNAMES
)
