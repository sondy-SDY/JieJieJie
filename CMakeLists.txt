cmake_minimum_required(VERSION 3.24)
project(JieJieJie VERSION 0.5.0 LANGUAGES CXX RC)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT WIN32)
  message(FATAL_ERROR "JieJieJie is a native Windows 10/11 application")
endif()

add_executable(JieJieJie WIN32
  src/common.cpp
  src/main.cpp
  src/app.cpp
  src/config.cpp
  src/hotkey.cpp
  src/theme.cpp
  src/image.cpp
  src/image_edit.cpp
  src/glass_ui.cpp
  src/overlay.cpp
  src/scroll_capture.cpp
  src/pin_window.cpp
  src/ai.cpp
  src/translation_overlay.cpp
  src/local_api.cpp
  src/settings_window.cpp
  src/JieJieJie.rc
)

target_compile_features(JieJieJie PRIVATE cxx_std_20)
target_include_directories(JieJieJie PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(JieJieJie PRIVATE
  UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
  WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000
  JIEJIEJIE_VERSION="${PROJECT_VERSION}"
)
target_compile_options(JieJieJie PRIVATE
  $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
)
target_link_libraries(JieJieJie PRIVATE
  gdiplus winhttp crypt32 shlwapi shell32 ole32 oleaut32
  uiautomationcore comctl32 comdlg32 dwmapi uxtheme ws2_32 windowscodecs
)

set_target_properties(JieJieJie PROPERTIES
  OUTPUT_NAME "捷截桀"
  VS_DPI_AWARE "PerMonitor"
)

add_custom_command(TARGET JieJieJie POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_SOURCE_DIR}/scripts" "$<TARGET_FILE_DIR:JieJieJie>/scripts"
)

include(CTest)
if(BUILD_TESTING)
  add_executable(config_test tests/config_test.cpp
    src/common.cpp src/config.cpp src/theme.cpp src/image.cpp)
  target_compile_features(config_test PRIVATE cxx_std_20)
  target_compile_options(config_test PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>)
  target_compile_definitions(config_test PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
    WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000)
  target_include_directories(config_test PRIVATE src)
  target_link_libraries(config_test PRIVATE
    gdiplus crypt32 shlwapi shell32 ole32 oleaut32 windowscodecs)
  add_test(NAME config COMMAND config_test)
  add_executable(clipboard_test tests/clipboard_test.cpp
    src/common.cpp src/config.cpp src/theme.cpp src/image.cpp)
  target_compile_features(clipboard_test PRIVATE cxx_std_20)
  target_compile_options(clipboard_test PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>)
  target_compile_definitions(clipboard_test PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
    WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000)
  target_include_directories(clipboard_test PRIVATE src)
  target_link_libraries(clipboard_test PRIVATE
    gdiplus crypt32 shlwapi shell32 ole32 oleaut32 windowscodecs)
  add_test(NAME clipboard COMMAND clipboard_test)
  set_tests_properties(clipboard PROPERTIES RUN_SERIAL TRUE)
  add_executable(scroll_stitch_test
    tests/scroll_stitch_test.cpp
    src/common.cpp src/config.cpp src/theme.cpp src/image.cpp src/scroll_capture.cpp
  )
  target_compile_features(scroll_stitch_test PRIVATE cxx_std_20)
  target_compile_options(scroll_stitch_test PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
  target_compile_definitions(scroll_stitch_test PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
    WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000
    JIEJIEJIE_VERSION="${PROJECT_VERSION}"
  )
  target_include_directories(scroll_stitch_test PRIVATE src)
  target_link_libraries(scroll_stitch_test PRIVATE
    gdiplus crypt32 shlwapi shell32 ole32 oleaut32 uiautomationcore windowscodecs
  )
  add_test(NAME scroll_stitch COMMAND scroll_stitch_test)

  add_executable(translation_overlay_test
    tests/translation_overlay_test.cpp
    src/translation_overlay.cpp
  )
  target_compile_features(translation_overlay_test PRIVATE cxx_std_20)
  target_compile_options(translation_overlay_test PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
  target_compile_definitions(translation_overlay_test PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
    WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000
    JIEJIEJIE_VERSION="${PROJECT_VERSION}"
  )
  target_include_directories(translation_overlay_test PRIVATE src)
  target_link_libraries(translation_overlay_test PRIVATE gdiplus)
  add_test(NAME translation_overlay COMMAND translation_overlay_test)

  add_executable(ai_endpoint_test
    tests/ai_endpoint_test.cpp
    src/common.cpp src/config.cpp src/theme.cpp src/image.cpp src/ai.cpp
  )
  target_compile_features(ai_endpoint_test PRIVATE cxx_std_20)
  target_compile_options(ai_endpoint_test PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
  target_compile_definitions(ai_endpoint_test PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
    WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000
    JIEJIEJIE_VERSION="${PROJECT_VERSION}"
  )
  target_include_directories(ai_endpoint_test PRIVATE src)
  target_link_libraries(ai_endpoint_test PRIVATE
    gdiplus winhttp crypt32 shlwapi shell32 ole32 oleaut32 windowscodecs
  )
  add_test(NAME ai_endpoint COMMAND ai_endpoint_test)

  add_executable(theme_test tests/theme_test.cpp src/theme.cpp)
  target_compile_features(theme_test PRIVATE cxx_std_20)
  target_compile_options(theme_test PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
  target_compile_definitions(theme_test PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
    WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000
  )
  target_include_directories(theme_test PRIVATE src)
  target_link_libraries(theme_test PRIVATE gdiplus)
  add_test(NAME theme COMMAND theme_test)

  add_executable(hotkey_test tests/hotkey_test.cpp src/hotkey.cpp)
  target_compile_features(hotkey_test PRIVATE cxx_std_20)
  target_compile_options(hotkey_test PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
  target_compile_definitions(hotkey_test PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
    WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000
  )
  target_include_directories(hotkey_test PRIVATE src)
  add_test(NAME hotkey COMMAND hotkey_test)

  add_executable(image_edit_test tests/image_edit_test.cpp src/image_edit.cpp)
  target_compile_features(image_edit_test PRIVATE cxx_std_20)
  target_compile_options(image_edit_test PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
  target_compile_definitions(image_edit_test PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
    WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000
  )
  target_include_directories(image_edit_test PRIVATE src)
  add_test(NAME image_edit COMMAND image_edit_test)
endif()

install(TARGETS JieJieJie RUNTIME DESTINATION .)
install(FILES scripts/windows-ocr.ps1 DESTINATION scripts)
