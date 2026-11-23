# SPDX-License-Identifier: GPL-3.0-or-later

function(run_corpus mode wav expected_summary expected_message)
  execute_process(
    COMMAND "${DECODER}" "--${mode}" "${wav}"
    RESULT_VARIABLE decoder_status
    OUTPUT_VARIABLE decoder_output
    ERROR_VARIABLE decoder_error
    TIMEOUT 80)

  if(NOT decoder_status EQUAL 0)
    message(FATAL_ERROR
      "${mode} corpus decode failed (${decoder_status}): ${decoder_error}")
  endif()

  set(combined_output "${decoder_output}\n${decoder_error}")
  string(FIND "${combined_output}" "${expected_summary}" summary_position)
  string(FIND "${combined_output}" "${expected_message}" message_position)
  if(summary_position EQUAL -1 OR message_position EQUAL -1)
    message(FATAL_ERROR
      "${mode} corpus output missed an expected anchor:\n${combined_output}")
  endif()

  message(STATUS "${mode} recorded corpus passed: ${expected_message}")
endfunction()

run_corpus("ft8" "${FT8_WAV}" "FT8 native:" "CQ KD2WRM FN21")
run_corpus("ft4" "${FT4_WAV}" "FT4 native:" "CQ WD5BKT EM83")
