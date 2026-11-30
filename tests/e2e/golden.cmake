# Runs ahs-run and compares its VCD with the golden file. To accept new output,
# copy OUTPUT over GOLDEN after reviewing the difference.
execute_process(
  COMMAND ${AHS_RUN} ${PROJECT} --design ${DESIGN} --time ${TIME} --vcd ${OUTPUT}
  RESULT_VARIABLE result)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "ahs-run failed with ${result}")
endif()
execute_process(
  COMMAND ${CMAKE_COMMAND} -E compare_files ${OUTPUT} ${GOLDEN}
  RESULT_VARIABLE different)
if(different)
  message(FATAL_ERROR "${OUTPUT} differs from ${GOLDEN}")
endif()
