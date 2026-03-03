#!/bin/sh

export XDG_RUNTIME_DIR=/run/user/$(id -u)
Xwayland -fullscreen -geometry 1920x1080 :1 &
#Xwayland -fullscreen -geometry 1600x900 :1 &
#Xwayland -geometry 1920x1080 -decorate :1 &
sleep 2
DISPLAY=:1 @BIN_INSTALL_DIR@/starttde
