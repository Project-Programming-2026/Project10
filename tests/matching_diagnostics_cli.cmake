cmake_minimum_required(VERSION 3.20)
# 4人・4ラウンド・評価間隔2のrunで、診断CSVの値と上書き拒否を確かめる。
file(REMOVE_RECURSE "${TEST_ROOT}")
file(MAKE_DIRECTORY "${TEST_ROOT}")
file(WRITE "${TEST_ROOT}/run-id.txt" "1\n")
set(header "round,components,max_component,mean_unique_opponents,repeat_rate,mean_abs_side_imbalance")

function(prepare case)
  set(directory "${TEST_ROOT}/${case}/runs/run_0001")
  file(MAKE_DIRECTORY "${directory}")
  file(WRITE "${directory}/config.json"
    "{\"run_id\":1,\"num_players\":4,\"matches_per_player\":4,"
    "\"evaluation_interval_matches_per_player\":2,\"rating_period_matches_per_player\":2,"
    "\"files\":{\"players\":\"players.csv\",\"matches\":\"matches.csv\"}}")
  file(WRITE "${directory}/players.csv" "player_id\n0\n1\n2\n3\n")
  # 1〜2ラウンド目で全員がつながり、3ラウンド目は向きを逆にした再戦、4ラウンド目は初対戦。
  file(WRITE "${directory}/matches.csv" "match_id,period_id,player_a,player_b,result_a\n"
    "0,0,0,1,1\n1,0,2,3,0\n2,0,1,2,1\n3,0,3,0,0\n"
    "4,1,1,0,1\n5,1,3,2,0\n6,1,0,2,1\n7,1,1,3,0\n")
  file(WRITE "${directory}/conditions.csv" "match_id,z\n"
    "0,1\n1,1\n2,1\n3,-1\n4,-1\n5,1\n6,1\n7,1\n")
endfunction()

function(invoke case error)
  execute_process(COMMAND "${PROGRAM}"
    WORKING_DIRECTORY "${TEST_ROOT}/${case}" INPUT_FILE "${TEST_ROOT}/run-id.txt"
    RESULT_VARIABLE status ERROR_VARIABLE stderr OUTPUT_QUIET)
  if((error STREQUAL "" AND NOT status STREQUAL "0") OR
     (NOT error STREQUAL "" AND (status STREQUAL "0" OR NOT stderr MATCHES "${error}")))
    message(FATAL_ERROR "${case}: unexpected exit ${status}: ${stderr}")
  endif()
  if(EXISTS "${TEST_ROOT}/${case}/runs/.run_0001.lock")
    message(FATAL_ERROR "${case}: run lock was left behind")
  endif()
endfunction()

prepare(valid)
invoke(valid "")
set(output "${TEST_ROOT}/valid/runs/run_0001/diagnostics.csv")
file(READ "${output}" actual)
# 2ラウンド後: 1成分、相手2人、再戦0、先後の差(+2,0,0,−2)。
# 4ラウンド後: 相手3人、再戦2/8、先後の差(+4,0,−2,−2)。
set(expected "${header}\n2,1,4,2,0,1\n4,1,4,3,0.25,2\n")
if(NOT actual STREQUAL expected)
  message(FATAL_ERROR "unexpected diagnostics:\n${actual}")
endif()

# 2回目は既存の結果を上書きしない。
invoke(valid "すでに存在")
file(READ "${output}" again)
if(NOT again STREQUAL expected)
  message(FATAL_ERROR "diagnostics.csv was overwritten")
endif()

prepare(no-conditions)
file(REMOVE "${TEST_ROOT}/no-conditions/runs/run_0001/conditions.csv")
invoke(no-conditions "conditions.csv")

prepare(unknown-player)
file(WRITE "${TEST_ROOT}/unknown-player/runs/run_0001/matches.csv"
  "match_id,period_id,player_a,player_b,result_a\n"
  "0,0,0,1,1\n1,0,2,4,0\n2,0,1,2,1\n3,0,3,0,0\n"
  "4,1,1,0,1\n5,1,3,2,0\n6,1,0,2,1\n7,1,1,3,0\n")
invoke(unknown-player "プレイヤーID")

prepare(missing-condition)
file(WRITE "${TEST_ROOT}/missing-condition/runs/run_0001/conditions.csv" "match_id,z\n0,1\n1,1\n")
invoke(missing-condition "欠落")

# 各人の試合数は合っていても、同じラウンドで2回対戦する履歴は拒否する。
prepare(same-round)
file(WRITE "${TEST_ROOT}/same-round/runs/run_0001/matches.csv"
  "match_id,period_id,player_a,player_b,result_a\n"
  "0,0,0,1,1\n1,0,0,2,0\n2,0,1,3,1\n3,0,2,3,0\n"
  "4,1,1,0,1\n5,1,3,2,0\n6,1,0,2,1\n7,1,1,3,0\n")
invoke(same-round "同じラウンド")

foreach(case no-conditions unknown-player missing-condition same-round)
  if(EXISTS "${TEST_ROOT}/${case}/runs/run_0001/diagnostics.csv")
    message(FATAL_ERROR "${case}: diagnostics.csv was written after an error")
  endif()
endforeach()
