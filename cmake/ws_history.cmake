list(APPEND JJJ_EXTRA_SOURCES
  src/history.cpp
  src/history_window.cpp
)

if(JJJ_WORKSTREAM STREQUAL "history")
  add_library(ws_history_obj OBJECT
    src/history.cpp
    src/history_window.cpp
  )
  target_link_libraries(ws_history_obj PRIVATE jjj_foundation)
  target_compile_options(ws_history_obj PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
endif()

if(BUILD_TESTING AND NOT TARGET history_test)
  add_executable(history_test
    tests/history_test.cpp
    src/history.cpp
  )
  target_link_libraries(history_test PRIVATE jjj_foundation)
  target_compile_options(history_test PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
  add_test(NAME history COMMAND history_test)
endif()
