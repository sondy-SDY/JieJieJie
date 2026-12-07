# Wave 2 Workstream: Pinboard v2, In-Process OCR & Offline QR (ws-pin-tools)
# NOTE: src/pin_window.cpp is already listed in root CMakeLists.txt for JJJ.exe.
# Only append newly introduced sources to JJJ_EXTRA_SOURCES.
list(APPEND JJJ_EXTRA_SOURCES
  src/ocr.cpp
  src/qr.cpp
  src/ocr_ai_sheet.cpp
)

if(JJJ_WORKSTREAM STREQUAL "pin_tools")
  add_library(ws_pin_tools_obj OBJECT
    src/pin_window.cpp
    src/ocr.cpp
    src/qr.cpp
    src/ocr_ai_sheet.cpp
  )
  target_link_libraries(ws_pin_tools_obj PRIVATE jjj_foundation)
  target_compile_options(ws_pin_tools_obj PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
endif()

if(BUILD_TESTING)
  if(NOT TARGET ocr_test)
    add_executable(ocr_test
      tests/ocr_test.cpp
      src/ocr.cpp
    )
    target_link_libraries(ocr_test PRIVATE jjj_foundation)
    add_test(NAME ocr COMMAND ocr_test)
  endif()

  if(NOT TARGET qr_test)
    add_executable(qr_test
      tests/qr_test.cpp
      src/qr.cpp
    )
    target_link_libraries(qr_test PRIVATE jjj_foundation)
    add_test(NAME qr COMMAND qr_test)
  endif()
endif()
