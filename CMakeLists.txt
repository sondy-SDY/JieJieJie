cmake_minimum_required(VERSION 3.24)
project(JJJ VERSION 1.0.0 LANGUAGES CXX RC)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT WIN32)
  message(FATAL_ERROR "JJJ is a native Windows 10/11 application")
endif()

set(JJJ_WORKSTREAM "ALL" CACHE STRING "ALL or studio|capture|pin_tools|ai_api|history")
set(JJJ_EXTRA_SOURCES "")

add_library(jjj_foundation STATIC
  src/common.cpp
  src/i18n.cpp
  src/theme.cpp
  src/config.cpp
  src/hotkey.cpp
  src/image.cpp
  src/glass_ui.cpp
)
target_compile_features(jjj_foundation PUBLIC cxx_std_20)
target_include_directories(jjj_foundation PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(jjj_foundation PUBLIC
  UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX STRICT
  WINVER=0x0A00 _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000
  JIEJIEJIE_VERSION="${PROJECT_VERSION}"
  JJJ_VERSION="${PROJECT_VERSION}"
)
target_compile_options(jjj_foundation PUBLIC
  $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
)
target_link_libraries(jjj_foundation PUBLIC
  gdiplus windowscodecs winhttp crypt32 shlwapi shell32 ole32 oleaut32
  uiautomationcore comctl32 comdlg32 dwmapi uxtheme ws2_32
  runtimeobject mfplat mfreadwrite mfuuid mf
)

include(CTest)

if(JJJ_WORKSTREAM STREQUAL "ALL" OR JJJ_WORKSTREAM STREQUAL "studio")
  include("${CMAKE_SOURCE_DIR}/cmake/ws_studio.cmake" OPTIONAL)
endif()
if(JJJ_WORKSTREAM STREQUAL "ALL" OR JJJ_WORKSTREAM STREQUAL "capture")
  include("${CMAKE_SOURCE_DIR}/cmake/ws_capture.cmake" OPTIONAL)
endif()
if(JJJ_WORKSTREAM STREQUAL "ALL" OR JJJ_WORKSTREAM STREQUAL "pin_tools")
  include("${CMAKE_SOURCE_DIR}/cmake/ws_pin_tools.cmake" OPTIONAL)
endif()
if(JJJ_WORKSTREAM STREQUAL "ALL" OR JJJ_WORKSTREAM STREQUAL "ai_api")
  include("${CMAKE_SOURCE_DIR}/cmake/ws_ai_api.cmake" OPTIONAL)
endif()
if(JJJ_WORKSTREAM STREQUAL "ALL" OR JJJ_WORKSTREAM STREQUAL "history")
  include("${CMAKE_SOURCE_DIR}/cmake/ws_history.cmake" OPTIONAL)
endif()

if(JJJ_WORKSTREAM STREQUAL "ALL")
  add_executable(JJJ WIN32
    src/main.cpp
    src/app.cpp
    src/image_edit.cpp
    src/overlay.cpp
    src/scroll_capture.cpp
    src/pin_window.cpp
    src/ai.cpp
    src/translation_overlay.cpp
    src/local_api.cpp
    src/settings_window.cpp
    ${JJJ_EXTRA_SOURCES}
    src/JieJieJie.rc
  )
  target_link_libraries(JJJ PRIVATE jjj_foundation)
  set_target_properties(JJJ PROPERTIES
    OUTPUT_NAME "JJJ"
    VS_DPI_AWARE "PerMonitor"
  )

  add_custom_command(TARGET JJJ POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:JJJ>/scripts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/scripts/windows-ocr.ps1"
            "$<TARGET_FILE_DIR:JJJ>/scripts/windows-ocr.ps1"
  )

  install(TARGETS JJJ RUNTIME DESTINATION .)
  install(FILES scripts/windows-ocr.ps1 DESTINATION scripts)
endif()

if(BUILD_TESTING)
  if(JJJ_WORKSTREAM STREQUAL "ALL")
    add_executable(config_test tests/config_test.cpp)
    target_link_libraries(config_test PRIVATE jjj_foundation)
    add_test(NAME config COMMAND config_test)

    add_executable(clipboard_test tests/clipboard_test.cpp)
    target_link_libraries(clipboard_test PRIVATE jjj_foundation)
    add_test(NAME clipboard COMMAND clipboard_test)
    set_tests_properties(clipboard PROPERTIES RUN_SERIAL TRUE)

    add_executable(theme_test tests/theme_test.cpp)
    target_link_libraries(theme_test PRIVATE jjj_foundation)
    add_test(NAME theme COMMAND theme_test)

    add_executable(hotkey_test tests/hotkey_test.cpp)
    target_link_libraries(hotkey_test PRIVATE jjj_foundation)
    add_test(NAME hotkey COMMAND hotkey_test)

    add_executable(i18n_test tests/i18n_test.cpp)
    target_link_libraries(i18n_test PRIVATE jjj_foundation)
    add_test(NAME i18n COMMAND i18n_test)

    # Wave 2 baseline tests (automatically superseded when cmake/ws_*.cmake registers them)
    if(NOT TARGET scroll_stitch_test)
      add_executable(scroll_stitch_test tests/scroll_stitch_test.cpp src/scroll_capture.cpp)
      target_link_libraries(scroll_stitch_test PRIVATE jjj_foundation)
      add_test(NAME scroll_stitch COMMAND scroll_stitch_test)
    endif()

    if(NOT TARGET translation_overlay_test)
      add_executable(translation_overlay_test tests/translation_overlay_test.cpp src/translation_overlay.cpp)
      target_link_libraries(translation_overlay_test PRIVATE jjj_foundation)
      add_test(NAME translation_overlay COMMAND translation_overlay_test)
    endif()

    if(NOT TARGET ai_endpoint_test)
      add_executable(ai_endpoint_test tests/ai_endpoint_test.cpp src/ai.cpp)
      target_link_libraries(ai_endpoint_test PRIVATE jjj_foundation)
      add_test(NAME ai_endpoint COMMAND ai_endpoint_test)
    endif()

    if(NOT TARGET image_edit_test)
      add_executable(image_edit_test tests/image_edit_test.cpp src/image_edit.cpp)
      target_link_libraries(image_edit_test PRIVATE jjj_foundation)
      add_test(NAME image_edit COMMAND image_edit_test)
    endif()
  endif()
endif()
