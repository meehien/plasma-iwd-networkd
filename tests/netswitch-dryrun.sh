#!/bin/bash
# Dry run of migration/netswitch.sh in a throwaway Arch container: stub nmcli
# serves fixture profiles; systemctl/systemd-run/ln are stubs that log.
# Usage (on the docker host):
#   docker run --rm -v "$PWD:$PWD" plasma-iwd-networkd-dev "$PWD/tests/netswitch-dryrun.sh"
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
STUB=$(mktemp -d); CALLS=$STUB/calls.log; : > "$CALLS"
export CALLS

cat > "$STUB/nmcli" <<'NM'
#!/bin/bash
# fixture: uuid|ssid|key-mgmt|psk|psk-flags|hidden|autoconnect|ipv4.method|addresses|gateway|dns
read -r -d '' DB <<'X' || true
u1|HomeNet|wpa-psk|hunter2 hunter2|0|no|yes|auto|||
u2|Café 6G|sae|pässword-123|0|no|yes|manual|192.0.2.10/24|192.0.2.1|192.0.2.1,1.1.1.1
u3|Library|||0|no|no|auto|||
u4|Hidden-Lab|wpa-psk|0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef|0|yes|yes|auto|||
u5|eduroam|wpa-eap||0|no|yes|auto|||
u6|Keyring Net|wpa-psk||1|no|yes|auto|||
X
args="$*"
case $args in
  "-t -f UUID,TYPE connection show") cut -d'|' -f1 <<<"$DB" | sed 's/$/:802-11-wireless/'; echo "w1:802-3-ethernet" ;;
  "-t -f NAME,TYPE,DEVICE connection show") echo "Wired connection 1:802-3-ethernet:" ;;
  -s\ -e\ no\ -g\ *\ connection\ show\ *)
    f=$5; u=$8; line=$(grep "^$u|" <<<"$DB") || exit 10
    case $f in
      802-11-wireless.ssid) n=2;; 802-11-wireless-security.key-mgmt) n=3;; 802-11-wireless-security.psk) n=4;;
      802-11-wireless-security.psk-flags) n=5;; 802-11-wireless.hidden) n=6;; connection.autoconnect) n=7;;
      ipv4.method) n=8;; ipv4.addresses) n=9;; ipv4.gateway) n=10;; ipv4.dns) n=11;; *) exit 0;;
    esac
    cut -d'|' -f$n <<<"$line" ;;
  *) echo "nmcli stub: unhandled: $args" >&2; exit 1 ;;
esac
NM
cat > "$STUB/systemctl" <<'SC'
#!/bin/bash
echo "systemctl $*" >> "$CALLS"
case "$*" in
  "is-active --quiet NetworkManager.service") exit 0 ;;
  "is-active --quiet netswitch-rollback.timer") exit 1 ;;
  is-enabled\ NetworkManager.service|is-enabled\ wpa_supplicant.service) echo enabled ;;
  is-enabled\ *) echo disabled ;;
  is-active\ *) echo inactive ;;
esac
exit 0
SC
cat > "$STUB/systemd-run" <<'SR'
#!/bin/bash
echo "systemd-run $*" >> "$CALLS"
# run the apply unit inline so its systemctl calls are recorded
[[ "$*" == *"--unit=netswitch-apply"* ]] && "${@: -2}" || true
SR
cat > "$STUB/ln" <<'LN'
#!/bin/bash
echo "ln $*" >> "$CALLS"
[[ "${@: -1}" == /etc/resolv.conf ]] && exit 0
exec /usr/bin/ln "$@"
LN
cat > "$STUB/networkctl" <<'NC'
#!/bin/bash
# as on a host with Docker: the bridge is routable but unmanaged
printf '  1 lo        loopback carrier    unmanaged\n  4 br-1234   bridge   routable   unmanaged\n136 wlan0     wlan     routable   configured\n'
NC
chmod +x "$STUB"/*
export PATH="$STUB:$PATH"
NS=$REPO/migration/netswitch.sh

echo "=================== preflight"; SUDO_USER=dev bash "$NS" preflight 2>&1 | sed -n '/Wi-Fi profiles/,/wired profiles/p'
echo "=================== install"; bash "$NS" install 2>&1 | sed 's/^[0-9-]* [0-9:]* //'
echo "=================== /var/lib/iwd"
for f in /var/lib/iwd/*; do echo "--- $(basename "$f") ($(stat -c %a "$f"))"; cat "$f"; done
echo "=================== static networkd file"; cat /etc/systemd/network/24-wireless-*.network
echo "=================== installed"; ls -l /etc/iwd/main.conf /etc/systemd/network/ /usr/local/sbin/netswitch | sed 's/^/  /'
echo "=================== switch"; : > "$CALLS"; bash "$NS" switch 7 2>&1 | sed 's/^[0-9-]* [0-9:]* //'
echo "--- calls:"; grep -vE "is-enabled" "$CALLS"
echo "--- saved state:"; cat /var/lib/netswitch/units.before | grep -E "enabled$" ; cat /var/lib/netswitch/resolv.before
echo "=================== rollback"; : > "$CALLS"; bash "$NS" rollback 2>&1 | sed 's/^[0-9-]* [0-9:]* //'
echo "--- calls:"; cat "$CALLS"
echo "=================== idempotent re-install keeps existing iwd files"; bash "$NS" install 2>&1 | grep -c "keep existing"
