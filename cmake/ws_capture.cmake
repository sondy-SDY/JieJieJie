# Wave 2 — Capture, Scroll & Recording Workstream (ws-capture)
# Only append NEW .cpp files to JJJ_EXTRA_SOURCES (overlay.cpp & scroll_capture.cpp
# are already listed in the root CMakeLists.txt JJJ executable target).
list(APPEND JJJ_EXTRA_SOURCES
  src/recorder.cpp
  src/color_ruler.cpp
)

if(JJJ_WORKSTREAM STREQUAL "capture")
  add_library(ws_capture_obj OBJECT
    src/overlay.cpp
    src/scroll_capture.cpp
    src/recorder.cpp
    src/color_ruler.cpp
  )
  target_link_libraries(ws_capture_obj PRIVATE jjj_foundation)
  target_compile_options(ws_capture_obj PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
endif()

if(BUILD_TESTING)
  if(NOT TARGET scroll_stitch_test)
    add_executable(scroll_stitch_test tests/scroll_stitch_test.cpp src/scroll_capture.cpp)
    target_link_libraries(scroll_stitch_test PRIVATE jjj_foundation)
    add_test(NAME scroll_stitch COMMAND scroll_stitch_test)
  endif()

  if(NOT TARGET color_ruler_test)
    add_executable(color_ruler_test tests/color_ruler_test.cpp src/color_ruler.cpp)
    target_link_libraries(color_ruler_test PRIVATE jjj_foundation)
    add_test(NAME color_ruler COMMAND color_ruler_test)
  endif()

  if(NOT TARGET recorder_test)
    add_executable(recorder_test tests/recorder_test.cpp src/recorder.cpp)
    target_link_libraries(recorder_test PRIVATE jjj_foundation)
    add_test(NAME recorder COMMAND recorder_test)
  endif()
endif()
