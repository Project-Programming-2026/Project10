
cmake_minimum_required(VERSION 3.20)
project(Project10 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PROJECT10_ENABLE_CUDA "Build CUDA support for NeuralSkill and RankNet training" OFF)
if(PROJECT10_ENABLE_CUDA)
  include(CheckLanguage)
  check_language(CUDA)
  if(CMAKE_CUDA_COMPILER)
    enable_language(CUDA)
    set(CMAKE_CUDA_STANDARD 17)
    set(CMAKE_CUDA_STANDARD_REQUIRED ON)
  else()
    message(WARNING "CUDA compiler unavailable. Model training will use the CPU.")
  endif()
endif()

# 同梱ヘッダーだけを使用し、構成時のダウンロードを行わない。
add_library(project10_json INTERFACE)
target_include_directories(project10_json SYSTEM INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
)
add_library(nlohmann_json::nlohmann_json ALIAS project10_json)

add_library(project10_core
  src/io/config.cpp
  src/io/csv.cpp
  src/io/process.cpp
  src/io/rating_cli.cpp
  src/io/sha256.cpp
  src/simulation/players.cpp
  src/simulation/latent_parameters.cpp
  src/simulation/probit.cpp
  src/simulation/win_probability.cpp
  src/simulation/matches.cpp
  src/simulation/skill_matches.cpp
  src/ratings/glicko2.cpp
  src/ratings/ranked_glicko2.cpp
  src/simulation/run.cpp
  src/evaluation/MSE.cpp
  src/evaluation/experiment.cpp
  src/evaluation/ranking.cpp
  src/evaluation/online.cpp
  src/evaluation/reference.cpp
  src/ratings/trueskill.cpp
  src/ratings/neuralskill.cpp
  src/evaluation/run.cpp
  src/evaluation/files.cpp
  src/evaluation/reuse.cpp
  src/ratings/glicko.cpp
  src/ratings/elo.cpp
  src/ratings/advantage_elo.cpp
  src/ratings/integrated_prior.cpp
)
target_include_directories(project10_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_link_libraries(project10_core PRIVATE nlohmann_json::nlohmann_json)
if(PROJECT10_ENABLE_CUDA AND CMAKE_CUDA_COMPILER)
  target_sources(project10_core PRIVATE src/ratings/ranknet_cuda.cu src/ratings/neuralskill_cuda.cu)
  target_compile_definitions(project10_core PRIVATE PROJECT10_HAS_CUDA)
  target_compile_options(project10_core PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>)
endif()
if(MSVC)
  target_compile_options(project10_core PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/utf-8>")
else()
  target_compile_options(project10_core PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wpedantic>")
endif()

add_executable(project10 src/main.cpp)
target_link_libraries(project10 PRIVATE project10_core)
add_executable(project10_evaluate src/evaluate_main.cpp)
target_link_libraries(project10_evaluate PRIVATE project10_core)
add_executable(project10_trueskill src/trueskill_main.cpp)
target_link_libraries(project10_trueskill PRIVATE project10_core)
add_executable(project10_neuralskill src/neuralskill_main.cpp)
target_link_libraries(project10_neuralskill PRIVATE project10_core nlohmann_json::nlohmann_json)
add_executable(project10_glicko src/glicko_main.cpp)
target_link_libraries(project10_glicko PRIVATE project10_core)
add_library(project10_plotting src/evaluation/plot.cpp src/evaluation/experiment_plot.cpp)
target_link_libraries(project10_plotting PUBLIC project10_core PRIVATE nlohmann_json::nlohmann_json)
add_executable(project10_plot src/plot_main.cpp)
target_link_libraries(project10_plot PRIVATE project10_plotting)
add_executable(project10_predict src/predict_main.cpp)
target_link_libraries(project10_predict PRIVATE project10_core)
add_executable(project10_run src/run_main.cpp src/experiment_config.cpp src/experiment_run.cpp src/experiment_summary.cpp)
target_link_libraries(project10_run PRIVATE project10_plotting nlohmann_json::nlohmann_json)
target_include_directories(project10_run PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(project10_run PRIVATE
  PROJECT10_EXPERIMENT_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
  PROJECT10_EXPERIMENT_CONFIGURATION="$<CONFIG>"
  PROJECT10_EXPERIMENT_SYSTEM="${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_PROCESSOR}")
add_executable(project10_skill_matching src/skill_matches_main.cpp)
target_link_libraries(project10_skill_matching PRIVATE project10_core)
add_dependencies(project10_run project10_predict project10_glicko project10_trueskill project10_neuralskill)
if(MSVC)
  target_compile_options(project10_predict PRIVATE /utf-8)
  target_compile_options(project10_run PRIVATE /utf-8)
  target_compile_options(project10 PRIVATE /utf-8)
  target_compile_options(project10_evaluate PRIVATE /utf-8)
  target_compile_options(project10_trueskill PRIVATE /utf-8)
  target_compile_options(project10_neuralskill PRIVATE /utf-8)
  target_compile_options(project10_glicko PRIVATE /utf-8)
  target_compile_options(project10_plotting PRIVATE /W4 /utf-8)
  target_compile_options(project10_plot PRIVATE /utf-8)
else()
  target_compile_options(project10_plotting PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
include(cmake/IntegratedRating.cmake)
include(cmake/MatchingDiagnostics.cmake)
add_dependencies(project10_run project10 project10_integrated_build_info)
if(TARGET project10_integrated)
  add_dependencies(project10_run project10_integrated)
  target_compile_definitions(project10_run PRIVATE PROJECT10_RUN_HAS_INTEGRATED)
endif()
if(TARGET project10_matching_diagnostics)
  add_dependencies(project10_run project10_matching_diagnostics)
  target_compile_definitions(project10_run PRIVATE PROJECT10_RUN_HAS_MATCHING_DIAGNOSTICS)
endif()

if(BUILD_TESTING)
  find_program(PROJECT10_GNUPLOT NAMES gnuplot gnuplot-nox)
  add_executable(win_model_tests tests/win_model_tests.cpp)
  target_link_libraries(win_model_tests PRIVATE project10_core nlohmann_json::nlohmann_json)
  if(MSVC)
    target_compile_options(win_model_tests PRIVATE /utf-8)
  endif()
  add_test(NAME win_model_unit COMMAND win_model_tests
    "${CMAKE_CURRENT_BINARY_DIR}/test-work/win-model" "${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0008/config.json")
  # 既存の契約・描画検証を、モデルだけ変更した条件でも実行する。
  foreach(workflow comparison six_methods reuse)
    set(model_sample "${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0008/config.json")
    if(workflow STREQUAL "reuse")
      set(model_sample "${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0000/config.json")
    endif()
    foreach(mode contract render)
      add_test(NAME logistic_${workflow}_${mode} COMMAND "${CMAKE_COMMAND}"
        "-DPROGRAM=$<TARGET_FILE:project10_run>" "-DBIN=$<TARGET_FILE_DIR:project10_run>"
        "-DPROBE=$<TARGET_FILE:batch_probe>" "-DRENDERER=$<TARGET_FILE:batch_probe>"
        "-DEXE=${CMAKE_EXECUTABLE_SUFFIX}" "-DGNUPLOT=${PROJECT10_GNUPLOT}"
        "-DWIN_MODEL=logistic_1d" "-DMODE=${mode}" "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DSAMPLE_CONFIG=${model_sample}" "-DBASELINE=${CMAKE_CURRENT_SOURCE_DIR}/samples/glicko_baseline"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/${workflow}.cmake")
    endforeach()
    set_tests_properties(logistic_${workflow}_render PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: gnuplot")
  endforeach()
  add_executable(file_series_tests tests/file_series_tests.cpp)
  target_link_libraries(file_series_tests PRIVATE project10_plotting nlohmann_json::nlohmann_json)
  if(MSVC)
    target_compile_options(file_series_tests PRIVATE /utf-8)
  endif()
  add_test(NAME file_series_contract COMMAND file_series_tests
    "${CMAKE_CURRENT_BINARY_DIR}/test-work/file-series-contract" "$<TARGET_FILE:plot_renderer_stub>" contract)
  add_test(NAME file_series_cli COMMAND "${CMAKE_COMMAND}"
    "-DEVALUATOR=$<TARGET_FILE:project10_evaluate>" "-DPLOTTER=$<TARGET_FILE:project10_plot>"
    "-DRENDERER=$<TARGET_FILE:plot_renderer_stub>" "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/file_series.cmake")
  add_test(NAME file_series_render COMMAND file_series_tests
    "${CMAKE_CURRENT_BINARY_DIR}/test-work/file-series-render" "${PROJECT10_GNUPLOT}" render)
  set_tests_properties(file_series_render PROPERTIES SKIP_RETURN_CODE 77)
  add_executable(comparison_tests tests/comparison_tests.cpp)
  target_link_libraries(comparison_tests PRIVATE project10_core)
  if(MSVC)
    target_compile_options(comparison_tests PRIVATE /utf-8)
  endif()
  add_test(NAME comparison_unit COMMAND comparison_tests "${CMAKE_CURRENT_BINARY_DIR}/test-work/comparison-unit")
  foreach(mode contract render)
    add_test(NAME comparison_${mode}
      COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:project10_run>"
        "-DBIN=$<TARGET_FILE_DIR:project10_run>" "-DEXE=${CMAKE_EXECUTABLE_SUFFIX}"
        "-DPROBE=$<TARGET_FILE:batch_probe>" "-DGNUPLOT=${PROJECT10_GNUPLOT}"
        "-DMODE=${mode}" "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/comparison.cmake")
  endforeach()
  set_tests_properties(comparison_render PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: gnuplot")
  add_executable(six_methods_tests tests/six_methods_tests.cpp)
  target_link_libraries(six_methods_tests PRIVATE project10_core)
  if(MSVC)
    target_compile_options(six_methods_tests PRIVATE /utf-8)
  endif()
  add_test(NAME six_methods_unit COMMAND six_methods_tests "${CMAKE_CURRENT_BINARY_DIR}/test-work/six-unit")
  foreach(mode contract render)
    add_test(NAME six_methods_${mode}
      COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:project10_run>"
        "-DBIN=$<TARGET_FILE_DIR:project10_run>" "-DEXE=${CMAKE_EXECUTABLE_SUFFIX}"
        "-DPROBE=$<TARGET_FILE:batch_probe>" "-DGNUPLOT=${PROJECT10_GNUPLOT}"
        "-DMODE=${mode}" "-DSAMPLE_CONFIG=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0008/config.json"
        "-DBASELINE=${CMAKE_CURRENT_SOURCE_DIR}/samples/glicko_baseline"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/six_methods.cmake")
  endforeach()
  set_tests_properties(six_methods_render PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: gnuplot")
  add_executable(batch_probe tests/batch_probe.cpp)
  target_link_libraries(batch_probe PRIVATE project10_core)
  if(MSVC)
    target_compile_options(batch_probe PRIVATE /utf-8)
  endif()
  add_executable(trueskill_tests tests/trueskill_tests.cpp)
  target_link_libraries(trueskill_tests PRIVATE project10_core)
  if(MSVC)
    target_compile_options(trueskill_tests PRIVATE /utf-8)
  endif()
  add_test(NAME trueskill_unit COMMAND trueskill_tests "${CMAKE_CURRENT_BINARY_DIR}/test-work/trueskill-unit")
  add_test(NAME cli_trueskill
    COMMAND "${CMAKE_COMMAND}"
      "-DPROGRAM=$<TARGET_FILE:project10_trueskill>"
      "-DGENERATOR=$<TARGET_FILE:project10>"
      "-DEVALUATOR=$<TARGET_FILE:project10_evaluate>"
      "-DSAMPLE_CONFIG=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0000/config.json"
      "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/trueskill.cmake"
  )
  add_test(NAME cli_run_neuralskill
    COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:project10_run>"
      "-DGENERATOR=$<TARGET_FILE:project10>" "-DSKILL_MATCHING=$<TARGET_FILE:project10_skill_matching>"
      "-DRENDERER=$<TARGET_FILE:plot_renderer_stub>"
      "-DSAMPLE_CONFIG=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0008/config.json"
      "-DBASELINE=${CMAKE_CURRENT_SOURCE_DIR}/samples/glicko_baseline"
      "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/neuralskill_run.cmake")
  add_executable(run_services_tests tests/run_services_tests.cpp)
  target_link_libraries(run_services_tests PRIVATE project10_plotting nlohmann_json::nlohmann_json)
  if(MSVC)
    target_compile_options(run_services_tests PRIVATE /utf-8)
  endif()
  add_test(NAME run_services COMMAND run_services_tests
    "${CMAKE_CURRENT_BINARY_DIR}/test-work"
    "${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0000/config.json"
  )
  add_executable(plot_tests tests/plot_tests.cpp)
  target_link_libraries(plot_tests PRIVATE project10_core)
  add_executable(plot_renderer_stub tests/plot_renderer_stub.cpp)
  if(TARGET project10_integrated)
    add_test(NAME full_experiment COMMAND "${CMAKE_COMMAND}"
      "-DPROGRAM=$<TARGET_FILE:project10_run>" "-DINTEGRATED=$<TARGET_FILE:project10_integrated>"
      "-DPLOTTER=$<TARGET_FILE:project10_plot>" "-DGNUPLOT=${PROJECT10_GNUPLOT}" "-DSTUB=$<TARGET_FILE:plot_renderer_stub>"
      "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}" "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work/full-experiment"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/full_experiment.cmake")
  endif()
  if(MSVC)
    target_compile_options(plot_tests PRIVATE /utf-8)
    target_compile_options(plot_renderer_stub PRIVATE /utf-8)
  endif()
  add_test(NAME plot_csv_unit COMMAND plot_tests "${CMAKE_CURRENT_BINARY_DIR}/test-work/plot-csv")
  # 描画プログラムは実行時だけ必要。構成時の取得・必須化は行わない。
  foreach(mode contract render links)
    add_test(NAME reuse_${mode}
      COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:project10_run>"
        "-DRENDERER=$<TARGET_FILE:batch_probe>" "-DEXE=${CMAKE_EXECUTABLE_SUFFIX}"
        "-DGNUPLOT=${PROJECT10_GNUPLOT}" "-DMODE=${mode}"
        "-DSAMPLE_CONFIG=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0000/config.json"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/reuse.cmake"
    )
  endforeach()
  set_tests_properties(reuse_render PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: gnuplot")
  set_tests_properties(reuse_links PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: symbolic links")
  foreach(mode contract render)
    add_test(NAME batch_${mode}
      COMMAND "${CMAKE_COMMAND}"
        "-DPROGRAM=$<TARGET_FILE:project10_run>" "-DBIN=$<TARGET_FILE_DIR:project10_run>"
        "-DPROBE=$<TARGET_FILE:batch_probe>" "-DEXE=${CMAKE_EXECUTABLE_SUFFIX}"
        "-DGNUPLOT=${PROJECT10_GNUPLOT}" "-DMODE=${mode}"
        "-DSAMPLE_CONFIG=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0000/config.json"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/batch.cmake"
    )
  endforeach()
  set_tests_properties(batch_render PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: gnuplot")
  foreach(mode IN ITEMS contract render)
    if(mode STREQUAL "contract")
      set(plot_backend "$<TARGET_FILE:plot_renderer_stub>")
    else()
      set(plot_backend "${PROJECT10_GNUPLOT}")
    endif()
    add_test(NAME plot_${mode}
      COMMAND "${CMAKE_COMMAND}"
        "-DPROGRAM=$<TARGET_FILE:project10_plot>"
        "-DGNUPLOT=${plot_backend}"
        "-DSAMPLE_CONFIG=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0000/config.json"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
        "-DMODE=${mode}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/plot.cmake"
    )
  endforeach()
  set_tests_properties(plot_render PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: gnuplot")
  add_executable(evaluation_tests tests/evaluation_tests.cpp)
  target_link_libraries(evaluation_tests PRIVATE project10_core)
  if(MSVC)
    target_compile_options(evaluation_tests PRIVATE /utf-8)
  endif()
  add_test(NAME evaluation_unit COMMAND evaluation_tests "${CMAKE_CURRENT_BINARY_DIR}/test-work")
  add_executable(ranking_tests tests/ranking_tests.cpp)
  target_link_libraries(ranking_tests PRIVATE project10_plotting nlohmann_json::nlohmann_json)
  if(MSVC)
    target_compile_options(ranking_tests PRIVATE /utf-8)
  endif()
  add_test(NAME ranking_unit COMMAND ranking_tests
    "${CMAKE_CURRENT_BINARY_DIR}/test-work/ranking-unit" "$<TARGET_FILE:plot_renderer_stub>")
  add_test(NAME cli_evaluation
    COMMAND "${CMAKE_COMMAND}"
      "-DPROGRAM=$<TARGET_FILE:project10_evaluate>"
      "-DSAMPLE_CONFIG=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0000/config.json"
      "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/evaluation.cmake"
  )
  add_executable(simulation_tests tests/simulation_tests.cpp)
  target_link_libraries(simulation_tests PRIVATE project10_core)
  if(MSVC)
    target_compile_options(simulation_tests PRIVATE /utf-8)
  endif()
  add_test(NAME simulation_unit COMMAND simulation_tests)

  add_executable(glicko_tests tests/glicko_tests.cpp)
  target_link_libraries(glicko_tests PRIVATE project10_core)
  if(MSVC)
    target_compile_options(glicko_tests PRIVATE /utf-8)
  endif()
  add_test(NAME glicko_unit COMMAND glicko_tests)
  add_test(NAME cli_glicko
    COMMAND "${CMAKE_COMMAND}"
      "-DPROGRAM=$<TARGET_FILE:project10_glicko>"
      "-DGENERATOR=$<TARGET_FILE:project10>"
      "-DEVALUATOR=$<TARGET_FILE:project10_evaluate>"
      "-DSAMPLE_CONFIG=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0000/config.json"
      "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/glicko.cmake"
  )
  add_executable(elo_tests tests/elo_tests.cpp)
  target_link_libraries(elo_tests PRIVATE project10_core)
  if(MSVC)
    target_compile_options(elo_tests PRIVATE /utf-8)
  endif()
  add_test(NAME elo_unit COMMAND elo_tests)

  add_executable(advantage_elo_tests tests/advantage_elo_tests.cpp)
  target_link_libraries(advantage_elo_tests PRIVATE project10_core)
  if(MSVC)
    target_compile_options(advantage_elo_tests PRIVATE /utf-8)
  endif()
  add_test(NAME advantage_elo_unit COMMAND advantage_elo_tests)

  add_test(NAME cli_custom_rating_io COMMAND "${CMAKE_COMMAND}"
    "-DGENERATOR=$<TARGET_FILE:project10>" "-DPREDICT=$<TARGET_FILE:project10_predict>"
    "-DGLICKO=$<TARGET_FILE:project10_glicko>" "-DTRUESKILL=$<TARGET_FILE:project10_trueskill>"
    "-DEVALUATOR=$<TARGET_FILE:project10_evaluate>"
    "-DSAMPLE_NORMAL=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0008/config.json"
    "-DSAMPLE_COMPARISON=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0005/config.json"
    "-DBASELINE=${CMAKE_CURRENT_SOURCE_DIR}/samples/glicko_baseline"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/custom_rating_io.cmake")

  foreach(case generation reproducibility invalid_input invalid_config duplicate_keys missing_config
      overwrite output_paths symlink_outputs hardlink_outputs run_lock initial_scale seed_roles)
    add_test(NAME cli_${case}
      COMMAND "${CMAKE_COMMAND}"
        "-DPROGRAM=$<TARGET_FILE:project10>"
        "-DSAMPLE_CONFIG=${CMAKE_CURRENT_SOURCE_DIR}/configs/run_0000/config.json"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/test-work"
        "-DCASE=${case}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/generation.cmake"
    )
  endforeach()
  # Windowsではリンク作成権限がない環境がある。未検証を成功と混同しない。
  set_tests_properties(cli_symlink_outputs PROPERTIES
    SKIP_REGULAR_EXPRESSION "Symbolic link creation unavailable:"
  )
endif()
