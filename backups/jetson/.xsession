#!/bin/sh
# Desktop used for xrdp sessions only.
# The physical console still starts GNOME via gdm3 (/usr/share/xsessions/ubuntu.desktop).
export XDG_SESSION_TYPE=x11
export XDG_CURRENT_DESKTOP=XFCE
export XDG_SESSION_DESKTOP=xfce
export XDG_CONFIG_DIRS=/etc/xdg
exec startxfce4