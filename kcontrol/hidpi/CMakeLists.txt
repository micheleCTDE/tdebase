#################################################
#
#  Copyright (C) 2026 Trinity Desktop Project
#  This file is part of the Trinity Desktop Environment.
#
#################################################

include_directories(
  ${CMAKE_CURRENT_BINARY_DIR}
  ${TDE_INCLUDE_DIR}
  ${TQT_INCLUDE_DIRS}
)

tde_create_translated_desktop(
  SOURCE hidpi.desktop
  PO_DIR kcontrol-desktops
)

tde_add_kpart( kcm_hidpi AUTOMOC
  SOURCES hidpi.cpp hidpi.h
  LINK tdeui-shared
  DESTINATION ${PLUGIN_INSTALL_DIR}
)
