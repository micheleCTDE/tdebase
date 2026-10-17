#################################################
# KPixmapServer X11 reference lifecycle test
#################################################

include_directories( ${CMAKE_CURRENT_BINARY_DIR} )

tde_add_check_executable( kpixmapserver_lifecycle_test AUTOMOC
  SOURCES pixmapserver_lifecycle_test.cpp ../pixmapserver.cpp
  LINK tdeui-shared tdecore-shared ${TQT_LIBRARIES} X11
)

find_program( XVFB_RUN_EXECUTABLE xvfb-run )
find_program( XVFB_EXECUTABLE Xvfb )
find_program( DBUS_RUN_SESSION_EXECUTABLE dbus-run-session )

if( NOT XVFB_RUN_EXECUTABLE OR NOT XVFB_EXECUTABLE )
  message( FATAL_ERROR "The KPixmapServer test requires xvfb-run and Xvfb." )
endif( NOT XVFB_RUN_EXECUTABLE OR NOT XVFB_EXECUTABLE )
if( NOT DBUS_RUN_SESSION_EXECUTABLE )
  message( FATAL_ERROR "The KPixmapServer test requires dbus-run-session." )
endif( NOT DBUS_RUN_SESSION_EXECUTABLE )

add_test( NAME kdesktop/kpixmapserver_lifecycle_test
  COMMAND ${DBUS_RUN_SESSION_EXECUTABLE} -- ${XVFB_RUN_EXECUTABLE} -a
    $<TARGET_FILE:kpixmapserver_lifecycle_test> )
set_tests_properties( kdesktop/kpixmapserver_lifecycle_test PROPERTIES TIMEOUT 45 )
