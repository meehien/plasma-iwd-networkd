# Build/test image for the applet:
#   docker build -t plasma-iwd-networkd-dev tests/
FROM archlinux:latest
RUN pacman -Syu --noconfirm --needed base-devel git cmake ninja extra-cmake-modules \
      qt6-base qt6-declarative qt6-tools libplasma kirigami ki18n kcoreaddons ksvg kwindowsystem \
      plasma-sdk plasma-workspace plasma-desktop breeze breeze-icons noto-fonts \
      kauth polkit polkit-qt6 xorg-server-xvfb xorg-xwd xdotool imagemagick python-gobject python-dbus iwd iproute2 dbus dnsmasq
# no "pacman -Scc": it also drops the sync databases and later installs fail
ARG UID=1001
ARG GID=1001
RUN groupadd -g $GID dev && useradd -m -u $UID -g $GID -G wheel dev
