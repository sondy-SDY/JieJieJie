list(APPEND JJJ_EXTRA_SOURCES
  src/annotation.cpp
  src/beautifier.cpp
  src/beautifier_window.cpp
)

if(JJJ_WORKSTREAM STREQUAL "studio")
  add_library(ws_studio_obj OBJECT
    src/annotation.cpp
    src/beautifier.cpp
    src/beautifier_window.cpp
    src/image_edit.cpp
  )
  target_link_libraries(ws_studio_obj PRIVATE jjj_foundation)
  target_compile_options(ws_studio_obj PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
endif()

if(BUILD_TESTING)
  if(NOT TARGET annotation_test)
    add_executable(annotation_test
      tests/annotation_test.cpp
      src/annotation.cpp
    )
    target_link_libraries(annotation_test PRIVATE jjj_foundation)
    add_test(NAME annotation COMMAND annotation_test)
  endif()

  if(NOT TARGET beautifier_test)
    add_executable(beautifier_test
      tests/beautifier_test.cpp
      src/beautifier.cpp
    )
    target_link_libraries(beautifier_test PRIVATE jjj_foundation)
    add_test(NAME beautifier COMMAND beautifier_test)
  endif()

  if(NOT TARGET image_edit_test)
    add_executable(image_edit_test
      tests/image_edit_test.cpp
      src/image_edit.cpp
      src/annotation.cpp
    )
    target_link_libraries(image_edit_test PRIVATE jjj_foundation)
    add_test(NAME image_edit COMMAND image_edit_test)
  endif()
endif()
