configure_file( starttde-xwayland.cmake starttde-xwayland @ONLY )

install(
  PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/starttde-xwayland
  DESTINATION ${BIN_INSTALL_DIR}
)

tde_create_translated_desktop(
  SOURCE tde-xwayland-weston.desktop.cmake
  DESTINATION ${DATA_INSTALL_DIR}/wayland-sessions
  PO_DIR tdm-sessions
)
