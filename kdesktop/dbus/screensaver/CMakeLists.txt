#################################################
#
#  (C) 2024 Emanoil Kotsev
#  deloptes (AT) gmail.com
#  (C) 2026 Sebastião Guerra
#
#  Improvements and feedback are welcome
#
#  This file is released under GPL >= 2
#
#################################################

find_program( DBUSXML2QT3_EXECUTABLE NAMES dbusxml2qt3 )
if( NOT DBUSXML2QT3_EXECUTABLE )
  tde_message_fatal(
    "dbusxml2qt3 is required to build the D-Bus ScreenSaver interface."
  )
endif()


include_directories(
  ${CMAKE_BINARY_DIR}
  ${CMAKE_CURRENT_BINARY_DIR}
  ${CMAKE_BINARY_DIR}/kdesktop
  ${CMAKE_SOURCE_DIR}/kdesktop
  ${TQT_INCLUDE_DIRS}
  ${TDE_INCLUDE_DIR}
  ${DBUS_1_TQT_INCLUDE_DIRS}
)


set( ScreenSaver_HDRS
  dbusbaseNode.h
  introspectableInterface.h
  screensaverInterface.h
  screensaverNode.h
  screensaverProxy.h
)

set( ScreenSaver_SRCS
  dbusbaseNode.cpp
  introspectableInterface.cpp
  screensaverInterface.cpp
  screensaverNode.cpp
  screensaverProxy.cpp
)


##### D-Bus ScreenSaver interface ##############

add_custom_command(
  OUTPUT ${ScreenSaver_HDRS} ${ScreenSaver_SRCS}
  COMMAND ${DBUSXML2QT3_EXECUTABLE}
          ${CMAKE_SOURCE_DIR}/kdesktop/dbus/interfaces/org.freedesktop.ScreenSaver.xml
  DEPENDS
    ${CMAKE_SOURCE_DIR}/kdesktop/dbus/interfaces/org.freedesktop.ScreenSaver.xml
  VERBATIM
)


##### dbusscreensaverservice ####################

set( target dbusscreensaverservice )

set( ${target}_SRCS
  dbusscreensaverservice.cpp
  screensaverInterfaceImpl.cpp
  screensaverdbuswatcher.cpp
  screensaverdbuswatcher.h
)

tde_add_library( ${target} STATIC_PIC AUTOMOC
  SOURCES ${${target}_SRCS} ${ScreenSaver_SRCS}
  LINK ${DBUS_1_TQT_LIBRARIES}
)
