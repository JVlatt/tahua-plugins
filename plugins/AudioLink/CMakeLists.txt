set(_core
    Config.h Config.cpp
    Analyzer.h Analyzer.cpp
    Engine.h Engine.cpp
    Osc.h Osc.cpp
    Recording.h Recording.cpp
    Spectrum.h Spectrum.cpp KickDetector.h KickDetector.cpp AudioCapture.h
    ReplaySession.h ReplaySession.cpp
    "${CMAKE_SOURCE_DIR}/external/pugixml/src/pugixml.cpp")
if(WIN32)
    list(APPEND _core AudioCaptureWin.cpp)
else()
    list(APPEND _core AudioCaptureMac.cpp)
endif()

if(WIN32)
    set(_imgui "${CMAKE_SOURCE_DIR}/external/imgui")
    set(_implot "${CMAKE_SOURCE_DIR}/external/implot")
    set(_editor EditorWin.cpp EditorUi.h EditorUi.cpp
        "${_imgui}/imgui.cpp" "${_imgui}/imgui_draw.cpp" "${_imgui}/imgui_tables.cpp" "${_imgui}/imgui_widgets.cpp"
        "${_imgui}/misc/cpp/imgui_stdlib.cpp"
        "${_imgui}/backends/imgui_impl_win32.cpp" "${_imgui}/backends/imgui_impl_dx11.cpp"
        "${_implot}/implot.cpp" "${_implot}/implot_items.cpp")
else()
    set(_editor EditorMac.cpp)
endif()

tahua_add_plugin(AudioLink
    ID      TE05
    TYPE    effect
    VERSION 1.0
    DESCRIPTION "Audio analysis (kick, tempo, drops) driving Resolume over OSC (no audio on macOS yet)"
    SOURCES AudioLink.h AudioLink.cpp Editor.h ${_core} ${_editor})
target_include_directories(AudioLink PRIVATE "${CMAKE_SOURCE_DIR}/external/pugixml/src")

if(WIN32)
    target_include_directories(AudioLink PRIVATE "${_imgui}" "${_imgui}/misc/cpp" "${_implot}")
    # Third-party sources: keep their warnings out of the build log.
    set_source_files_properties(
        "${_imgui}/imgui.cpp" "${_imgui}/imgui_draw.cpp" "${_imgui}/imgui_tables.cpp" "${_imgui}/imgui_widgets.cpp"
        "${_imgui}/misc/cpp/imgui_stdlib.cpp" "${_imgui}/backends/imgui_impl_win32.cpp" "${_imgui}/backends/imgui_impl_dx11.cpp"
        "${_implot}/implot.cpp" "${_implot}/implot_items.cpp"
        PROPERTIES COMPILE_OPTIONS /w)
endif()

# Offline test bench: replays a .taf recording (or a synthetic psytrance pattern) through the
# analyser and prints what it detects. Not shipped.
add_executable(AudioLinkReplay replay/Replay.cpp ${_core})
target_include_directories(AudioLinkReplay PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/external/pugixml/src")
target_compile_features(AudioLinkReplay PRIVATE cxx_std_17)
target_compile_definitions(AudioLinkReplay PRIVATE _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    target_compile_options(AudioLinkReplay PRIVATE /W4 /permissive- /utf-8)
endif()
set_target_properties(AudioLinkReplay PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/$<CONFIG>")

# Editor window without Resolume, fed by the synthetic track. Not shipped.
if(WIN32)
    add_executable(AudioLinkEditorDemo replay/EditorDemo.cpp ${_core} ${_editor})
    target_include_directories(AudioLinkEditorDemo PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/external/pugixml/src" "${_imgui}" "${_imgui}/misc/cpp" "${_implot}")
    target_compile_definitions(AudioLinkEditorDemo PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(AudioLinkEditorDemo PRIVATE /utf-8)
    set_target_properties(AudioLinkEditorDemo PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/$<CONFIG>")
endif()

# Scores the live analysis on whole DJ sets against references read on their separated drums. Not shipped.
add_executable(AudioLinkCalibrate replay/Calibrate.cpp ${_core})
target_include_directories(AudioLinkCalibrate PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/external/pugixml/src")
target_compile_features(AudioLinkCalibrate PRIVATE cxx_std_17)
target_compile_definitions(AudioLinkCalibrate PRIVATE _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    target_compile_options(AudioLinkCalibrate PRIVATE /W4 /permissive- /utf-8)
endif()
set_target_properties(AudioLinkCalibrate PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/$<CONFIG>")
