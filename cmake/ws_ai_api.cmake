# Wave 2 workstream: ws-ai-api (AI Vision, Visual Translation v2, Local API v2)
# NOTE: src/ai.cpp, src/translation_overlay.cpp, and src/local_api.cpp are already
# compiled into JJJ in CMakeLists.txt; do NOT append them to JJJ_EXTRA_SOURCES.

if(JJJ_WORKSTREAM STREQUAL "ai_api")
  add_library(ws_ai_api_obj OBJECT
    src/ai.cpp
    src/translation_overlay.cpp
    src/local_api.cpp
  )
  target_link_libraries(ws_ai_api_obj PRIVATE jjj_foundation)
  target_compile_options(ws_ai_api_obj PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus>
  )
endif()

if(BUILD_TESTING)
  if(NOT TARGET ai_endpoint_test)
    add_executable(ai_endpoint_test tests/ai_endpoint_test.cpp src/ai.cpp)
    target_link_libraries(ai_endpoint_test PRIVATE jjj_foundation)
    add_test(NAME ai_endpoint COMMAND ai_endpoint_test)
  endif()

  if(NOT TARGET translation_overlay_test)
    add_executable(translation_overlay_test tests/translation_overlay_test.cpp src/translation_overlay.cpp)
    target_link_libraries(translation_overlay_test PRIVATE jjj_foundation)
    add_test(NAME translation_overlay COMMAND translation_overlay_test)
  endif()

  if(NOT TARGET local_api_test)
    add_executable(local_api_test tests/local_api_test.cpp src/local_api.cpp)
    target_link_libraries(local_api_test PRIVATE jjj_foundation)
    add_test(NAME local_api COMMAND local_api_test)
  endif()
endif()
