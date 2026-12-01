# Copyright (c) 2026 Trinity Desktop Project
# This file is released under the GNU General Public License version 2 or later.

add_executable( ksysguardd-process-table-tests
  process_table_test.c ../ProcessTable.c
)
target_include_directories( ksysguardd-process-table-tests PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/..
)
target_compile_definitions( ksysguardd-process-table-tests PRIVATE
  PROCESS_TABLE_TESTING
)
add_test( NAME ksysguardd-process-table COMMAND ksysguardd-process-table-tests )
set_tests_properties( ksysguardd-process-table PROPERTIES TIMEOUT 30 )

add_library( process-fixture-preload SHARED procfs_fixture_preload.c )
target_link_libraries( process-fixture-preload ${CMAKE_DL_LIBS} )
add_dependencies( ksysguardd-process-table-tests process-fixture-preload )
file( MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/test-fixtures" )
find_program( PYTHON3_EXECUTABLE python3 )
if( PYTHON3_EXECUTABLE )
  add_test( NAME ksysguardd-process-table-protocol
    COMMAND ${PYTHON3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/process_table_protocol_test.py
      $<TARGET_FILE:ksysguardd>
      $<TARGET_FILE:process-fixture-preload>
      ${CMAKE_BINARY_DIR}/test-fixtures
  )
  set_tests_properties( ksysguardd-process-table-protocol PROPERTIES TIMEOUT 45 )
else()
  message( STATUS "Python 3 unavailable: skipping process table protocol test" )
endif()
