add_subdirectory(unit)

if(TARGET ahs_gui)
  add_subdirectory(gui)
endif()

if(AHS_HDL_TESTS)
  if(UNIX AND EXISTS ${AHS_OSS_CAD_ROOT}/bin/yosys)
    add_subdirectory(e2e)
  else()
    message(WARNING "OSS CAD Suite not found in '${AHS_OSS_CAD_ROOT}': "
            "skipping the HDL tests (set -DAHS_OSS_CAD_ROOT=<dir> or -DAHS_HDL_TESTS=OFF)")
  endif()
endif()
