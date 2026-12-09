# 保存済みの対戦履歴を読む追加診断（仕様書9.6節）。生成・推定・評価の
# 主要ターゲットはこのモジュールに依存しないため、OFFにしても動作は変わらない。
option(PROJECT10_ENABLE_MATCHING_DIAGNOSTICS "Build the optional matching diagnostics CLI" ON)

if(PROJECT10_ENABLE_MATCHING_DIAGNOSTICS)
  add_library(project10_matching_diagnostics_lib STATIC src/evaluation/matching_diagnostics.cpp)
  target_link_libraries(project10_matching_diagnostics_lib PUBLIC project10_core)
  add_executable(project10_matching_diagnostics src/matching_diagnostics_main.cpp)
  target_link_libraries(project10_matching_diagnostics PRIVATE project10_matching_diagnostics_lib)
  set(matching_diagnostics_targets project10_matching_diagnostics_lib project10_matching_diagnostics)

  if(BUILD_TESTING)
    add_executable(matching_diagnostics_tests tests/matching_diagnostics_tests.cpp)
    target_link_libraries(matching_diagnostics_tests PRIVATE project10_matching_diagnostics_lib)
    list(APPEND matching_diagnostics_targets matching_diagnostics_tests)
    add_test(NAME matching_diagnostics_unit COMMAND matching_diagnostics_tests)
    add_test(NAME matching_diagnostics_cli COMMAND "${CMAKE_COMMAND}"
      "-DPROGRAM=$<TARGET_FILE:project10_matching_diagnostics>"
      "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work/matching-diagnostics"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/matching_diagnostics_cli.cmake")
  endif()

  foreach(target IN LISTS matching_diagnostics_targets)
    if(MSVC)
      target_compile_options(${target} PRIVATE /utf-8 /W4)
    else()
      target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
  endforeach()
endif()
