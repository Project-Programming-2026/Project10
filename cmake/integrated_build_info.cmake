set(commit nullptr)
set(dirty nullptr)
if(EXISTS "${GIT}")
  file(REAL_PATH "${SOURCE}" source_path)
  execute_process(COMMAND "${GIT}" rev-parse --show-toplevel
    WORKING_DIRECTORY "${SOURCE}" RESULT_VARIABLE root_status
    OUTPUT_VARIABLE root OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(root_status STREQUAL "0")
    file(REAL_PATH "${root}" root)
  endif()
  execute_process(COMMAND "${GIT}" rev-parse --verify HEAD
    WORKING_DIRECTORY "${SOURCE}" RESULT_VARIABLE sha_status
    OUTPUT_VARIABLE sha OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  execute_process(COMMAND "${GIT}" status --porcelain --untracked-files=normal
    WORKING_DIRECTORY "${SOURCE}" RESULT_VARIABLE git_status
    OUTPUT_VARIABLE status OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(root STREQUAL source_path AND sha_status STREQUAL "0" AND git_status STREQUAL "0" AND
     sha MATCHES "^[0-9a-f]+$")
    set(commit "\"${sha}\"")
    set(dirty false)
    if(NOT status STREQUAL "")
      set(dirty true)
    endif()
  endif()
endif()
if(REQUIRED AND commit STREQUAL "nullptr")
  message(FATAL_ERROR "project10_integrated requires a readable Git checkout")
endif()
# 内容が同じ場合はタイムスタンプを保持する。
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT [=[
#pragma once
#define PROJECT10_INTEGRATED_GIT_SHA @commit@
#define PROJECT10_INTEGRATED_GIT_DIRTY @dirty@
]=] @ONLY)
