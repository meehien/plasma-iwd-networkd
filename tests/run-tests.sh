#!/bin/sh
# Run inside the dev container as root: starts a system bus, real
# systemd-networkd on test links and mock iwd, then runs the tests as the
# unprivileged "dev" user (member of wheel, like a desktop user).
# The build must be installed first (cmake --install) so the KAuth helper,
# its D-Bus activation file and polkit action exist.
# Test routes get high metrics so the container keeps its own default route.
set -e
BUILD=${1:-build}
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p /run/dbus /etc/systemd/network /run/systemd/netif
pgrep -x dbus-daemon >/dev/null || dbus-daemon --system --fork
# pick up D-Bus policy/activation files installed since the bus started (KAuth helper)
dbus-send --system --type=method_call --dest=org.freedesktop.DBus / org.freedesktop.DBus.ReloadConfig 2>/dev/null || true
# polkit for the 802.1X helper: no logind/agent here, so a rule grants "dev" the action
mkdir -p /etc/polkit-1/rules.d
cat > /etc/polkit-1/rules.d/50-iwdnetworkd-test.rules <<'RULES'
polkit.addRule(function(action, subject) {
    if (action.id == "org.iwdnetworkd.provision.write" && subject.user == "dev")
        return polkit.Result.YES;
});
RULES
busctl --system status org.freedesktop.PolicyKit1 >/dev/null 2>&1 || (/usr/lib/polkit-1/polkitd --no-debug > /tmp/polkitd.log 2>&1 &)
rm -f /var/lib/iwd/*.8021x
for l in dummy0 wlan0; do ip link show $l >/dev/null 2>&1 || ip link add $l type dummy; done
ip link show veth-test >/dev/null 2>&1 || ip link add veth-test type veth peer name veth-peer
printf '[Match]\nName=dummy0\n[Network]\nAddress=192.168.50.10/24\nAddress=fd00:50::10/64\nDNS=192.168.50.1\n[Route]\nGateway=192.168.50.1\nMetric=2000\n' > /etc/systemd/network/20-dummy.network
printf '[Match]\nName=wlan0\n[Network]\nAddress=10.77.0.23/24\nDNS=10.77.0.1\n[Route]\nGateway=10.77.0.1\nMetric=3000\n' > /etc/systemd/network/25-wireless.network
chown -R systemd-network /run/systemd/netif
if ! busctl --system status org.freedesktop.network1 >/dev/null 2>&1; then
  setpriv --reuid=systemd-network --regid=systemd-network --init-groups \
    --inh-caps=+net_admin,+net_bind_service,+net_broadcast,+net_raw \
    --ambient-caps=+net_admin,+net_bind_service,+net_broadcast,+net_raw \
    /usr/lib/systemd/systemd-networkd > /tmp/networkd.log 2>&1 &
fi
networkctl reload 2>/dev/null || true  # pick up rewritten .network files
pkill -f "mock_iw[d].py" || true
python -I "$HERE/mock_iwd.py" > /tmp/mock_iwd.log 2>&1 &
sleep 2
# the live-update test toggles dummy0 via sudo
echo 'dev ALL=(root) NOPASSWD: /usr/bin/ip' > /etc/sudoers.d/dev-ip
pkill -f "http_check_serve[r]" || true
python -I "$HERE/http_check_server.py" 18080 > /tmp/http_check.log 2>&1 &
su dev -c "cd '$BUILD' && QT_LOGGING_RULES='*.debug=false' ./bin/enterpriseprofiletest && QT_LOGGING_RULES='*.debug=false' ./bin/backendtest"
# plasma-nm compatibility module (only when built with -DBUILD_NM_COMPAT=ON)
if [ -x "$BUILD/bin/nmcompattest" ]; then
    su dev -c "cd '$BUILD' && QML_IMPORT_PATH='$BUILD/bin' QT_LOGGING_RULES='*.debug=false' ./bin/nmcompattest"
fi
