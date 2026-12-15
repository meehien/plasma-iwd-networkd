#!/bin/bash
# netswitch.sh: move a machine from NetworkManager (+wpa_supplicant) to
# iwd + systemd-networkd + systemd-resolved, with an automatic rollback.
#
#   sudo ./netswitch.sh preflight        read-only report, changes nothing
#   sudo ./netswitch.sh install          copy configs, convert NM Wi-Fi profiles
#                                        to /var/lib/iwd (services untouched)
#   sudo ./netswitch.sh switch [MIN]     switch services; rolls back to
#                                        NetworkManager after MIN minutes (10)
#                                        unless confirmed
#   sudo ./netswitch.sh confirm          keep the new setup (cancel rollback)
#   sudo ./netswitch.sh rollback         back to NetworkManager now
#   sudo ./netswitch.sh status
#   sudo ./netswitch.sh update-config    after switching: install the current
#                                        .network defaults and apply them
#
# "switch" does its work in a transient systemd unit, so it survives the SSH
# session dropping when Wi-Fi reconnects. Secrets are never printed.
set -euo pipefail

HERE=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
STATE=/var/lib/netswitch
LOG=/var/log/netswitch.log
SELF=/usr/local/sbin/netswitch
NEW_UNITS=(iwd.service systemd-networkd.service systemd-networkd.socket systemd-networkd-wait-online.service systemd-resolved.service)
OLD_UNITS=(NetworkManager.service NetworkManager-wait-online.service NetworkManager-dispatcher.service wpa_supplicant.service)

log() { printf '%s %s\n' "$(date '+%F %T')" "$*" | tee -a "$LOG" >&2; }
die() { log "ERROR: $*"; exit 1; }
need_root() { [[ $EUID -eq 0 ]] || die "run with sudo"; }
have_nm() { systemctl is-active --quiet NetworkManager.service && command -v nmcli >/dev/null; }

iwd_file_name() { # SSID TYPE -> file name used by iwd (src/storage.c)
    local ssid=$1 type=$2 LC_ALL=C
    if [[ $ssid =~ ^[A-Za-z0-9_\ -]+$ ]]; then
        printf '%s.%s' "$ssid" "$type"
    else
        printf '=%s.%s' "$(printf '%s' "$ssid" | od -An -tx1 | tr -d ' \n')" "$type"
    fi
}

nm_field() { nmcli -s -e no -g "$2" connection show "$1" 2>/dev/null || true; }

nm_wifi_uuids() { nmcli -t -f UUID,TYPE connection show | awk -F: '$2=="802-11-wireless"{print $1}'; }

# ---------------------------------------------------------------- preflight --
cmd_preflight() {
    need_root
    echo "== packages"
    pacman -Q iwd systemd qt6-base libplasma plasma-nm 2>&1 | sed 's/^/  /' || true
    echo "== desktop user groups (iwd allows wheel or netdev)"
    local u=${SUDO_USER:-}
    if [[ -n $u ]]; then
        if id -nG "$u" | tr ' ' '\n' | grep -qxE 'wheel|netdev'; then echo "  $u: ok ($(id -nG "$u"))"; else echo "  $u: NOT in wheel/netdev: fix with: usermod -aG wheel $u"; fi
    fi
    echo "== services"
    for s in "${OLD_UNITS[@]}" "${NEW_UNITS[@]}" docker.service; do
        printf '  %-40s %s / %s\n' "$s" "$(systemctl is-enabled "$s" 2>/dev/null || true)" "$(systemctl is-active "$s" 2>/dev/null || true)"
    done
    echo "== links"; ip -br link | sed 's/^/  /'
    echo "== addresses"; ip -br -4 addr | sed 's/^/  /'
    echo "== default routes"; ip route show default | sed 's/^/  /'
    echo "== /etc/resolv.conf"; echo "  $(ls -l /etc/resolv.conf | sed 's/.*resolv.conf/resolv.conf/')"
    echo "== existing networkd/iwd config (would be backed up)"
    ls -1 /etc/systemd/network/ /etc/iwd/ /var/lib/iwd/ 2>/dev/null | sed 's/^/  /' || true
    if have_nm; then
        echo "== NetworkManager Wi-Fi profiles (secrets not shown)"
        local uuid
        while read -r uuid; do
            printf '  %-28s key-mgmt=%-9s ipv4=%-7s hidden=%-3s autoconnect=%-3s psk-flags=%s\n' \
                "$(nm_field "$uuid" 802-11-wireless.ssid)" \
                "$(nm_field "$uuid" 802-11-wireless-security.key-mgmt)" \
                "$(nm_field "$uuid" ipv4.method)" \
                "$(nm_field "$uuid" 802-11-wireless.hidden)" \
                "$(nm_field "$uuid" connection.autoconnect)" \
                "$(nm_field "$uuid" 802-11-wireless-security.psk-flags)"
        done < <(nm_wifi_uuids)
        echo "  (psk-flags other than 0 means the secret is in a user keyring: enter it once in the applet)"
        echo "== NetworkManager wired profiles"
        nmcli -t -f NAME,TYPE,DEVICE connection show | awk -F: '$2=="802-3-ethernet"{print "  "$0}' || true
    else
        echo "== NetworkManager is not running: no profiles to convert"
    fi
    echo "== iwd driver"; echo "  $(basename "$(readlink -f /sys/class/net/wlan0/device/driver 2>/dev/null)" 2>/dev/null || echo unknown)"
}

# ------------------------------------------------------------------ install --
backup() { # copy an existing file under $STATE/backup before overwriting
    local f=$1
    [[ -e $f ]] || return 0
    mkdir -p "$STATE/backup$(dirname "$f")"
    [[ -e $STATE/backup$f ]] || cp -a "$f" "$STATE/backup$f"
}

put() { # put SRC DEST MODE
    backup "$2"
    install -D -m "$3" "$1" "$2"
    log "installed $2"
}

convert_profiles() {
    have_nm || { log "NetworkManager not running: skipping profile conversion"; return 0; }
    install -d -m 700 /var/lib/iwd
    local uuid ssid km psk hidden auto method type file
    while read -r uuid; do
        ssid=$(nm_field "$uuid" 802-11-wireless.ssid)
        km=$(nm_field "$uuid" 802-11-wireless-security.key-mgmt)
        hidden=$(nm_field "$uuid" 802-11-wireless.hidden)
        auto=$(nm_field "$uuid" connection.autoconnect)
        method=$(nm_field "$uuid" ipv4.method)
        [[ -n $ssid ]] || continue
        case $km in
            wpa-psk|sae) type=psk ;;
            ''|owe) type=open ;;
            wpa-eap|ieee8021x) log "skip '$ssid': 802.1X: set it up again in the applet (Connect on the network)"; continue ;;
            *) log "skip '$ssid': key-mgmt '$km' not supported by iwd"; continue ;;
        esac
        file=/var/lib/iwd/$(iwd_file_name "$ssid" "$type")
        if [[ -e $file ]]; then log "keep existing $file"; else
            psk=""
            [[ $type == psk ]] && psk=$(nm_field "$uuid" 802-11-wireless-security.psk)
            umask 077
            {
                if [[ $type == psk && -n $psk ]]; then
                    echo "[Security]"
                    if [[ $psk =~ ^[0-9A-Fa-f]{64}$ ]]; then echo "PreSharedKey=$psk"; else echo "Passphrase=$psk"; fi
                    echo
                fi
                echo "[Settings]"
                [[ $auto == no ]] && echo "AutoConnect=false"
                [[ $hidden == yes ]] && echo "Hidden=true"
                true
            } > "$file"
            chmod 600 "$file"
            if [[ $type == psk && -z $psk ]]; then
                log "wrote $file without secret ('$ssid' stores it in a keyring): enter it once in the applet"
            else
                log "wrote $file"
            fi
        fi
        if [[ $method == manual ]]; then
            write_static "$uuid" "$ssid"
        fi
    done < <(nm_wifi_uuids)
}

write_static() { # NM manual IPv4 profile -> networkd file matched on SSID
    local uuid=$1 ssid=$2 addr gw dns safe out glob
    # SSID= is a whitespace-separated glob list: turn spaces, glob and quote
    # characters into "?" and a leading "!" (inversion) as well.
    glob=$(printf '%s' "$ssid" | sed -e 's/[][*?\\"'"'"'[:space:]]/?/g' -e 's/^!/?/')
    addr=$(nm_field "$uuid" ipv4.addresses)
    gw=$(nm_field "$uuid" ipv4.gateway)
    dns=$(nm_field "$uuid" ipv4.dns)
    safe=$(printf '%s' "$ssid" | tr -c 'A-Za-z0-9_-' '_')
    out=/etc/systemd/network/24-wireless-$safe.network
    backup "$out"
    {
        echo "# Static IPv4 for '$ssid', converted from NetworkManager profile $uuid"
        echo "[Match]"; echo "Type=wlan"; echo "SSID=$glob"; echo
        echo "[Link]"; echo "RequiredForOnline=routable"; echo
        echo "[Network]"
        tr ',' '\n' <<<"$addr" | sed -n 's/^ *\(..*\)/Address=\1/p'
        [[ -n $gw ]] && echo "Gateway=$gw"
        tr ',' '\n' <<<"$dns" | sed -n 's/^ *\(..*\)/DNS=\1/p'
        echo "IgnoreCarrierLoss=3s"
    } > "$out"
    chmod 644 "$out"
    log "wrote $out (static $addr via ${gw:-no gateway})"
}

cmd_install() {
    need_root
    pacman -Q iwd >/dev/null 2>&1 || die "iwd is not installed: pacman -S iwd"
    mkdir -p "$STATE"
    put "$HERE/etc/iwd/main.conf" /etc/iwd/main.conf 644
    put "$HERE/etc/systemd/network/20-wired.network" /etc/systemd/network/20-wired.network 644
    put "$HERE/etc/systemd/network/25-wireless.network" /etc/systemd/network/25-wireless.network 644
    put "$HERE/etc/systemd/networkd.conf.d/10-keep-foreign-routes.conf" /etc/systemd/networkd.conf.d/10-keep-foreign-routes.conf 644
    put "$HERE/etc/systemd/system/systemd-networkd-wait-online.service.d/10-any.conf" \
        /etc/systemd/system/systemd-networkd-wait-online.service.d/10-any.conf 644
    install -D -m 755 "$(readlink -f "$0")" "$SELF"
    convert_profiles
    systemctl daemon-reload
    ensure_ntp
    log "install done; nothing is switched yet. Next: sudo netswitch switch"
}

# ------------------------------------------------------------------- switch --
save_state() {
    mkdir -p "$STATE"
    : > "$STATE/units.before"
    for s in "${OLD_UNITS[@]}" "${NEW_UNITS[@]}"; do
        echo "$s $(systemctl is-enabled "$s" 2>/dev/null || echo unknown)" >> "$STATE/units.before"
    done
    if [[ -L /etc/resolv.conf ]]; then
        echo "link $(readlink /etc/resolv.conf)" > "$STATE/resolv.before"
    else
        echo file > "$STATE/resolv.before"
        cp -a /etc/resolv.conf "$STATE/resolv.conf.before"
    fi
}

cmd_switch() {
    need_root
    local minutes=${1:-10}
    [[ -f /etc/iwd/main.conf && -f /etc/systemd/network/25-wireless.network ]] || die "run 'install' first"
    [[ -x $SELF ]] || die "run 'install' first"
    systemctl is-active --quiet netswitch-rollback.timer && die "a switch is already pending: confirm or rollback"
    save_state
    systemd-run --quiet --unit=netswitch-rollback --on-active="${minutes}min" --timer-property=AccuracySec=1s \
        "$SELF" rollback
    log "rollback to NetworkManager armed in ${minutes} min (cancel with: sudo netswitch confirm)"
    systemd-run --quiet --unit=netswitch-apply --collect "$SELF" _apply
    log "switch started in unit netswitch-apply; follow with: journalctl -fu netswitch-apply"
}

cmd__apply() {
    log "apply: stopping NetworkManager and wpa_supplicant"
    systemctl disable --now NetworkManager-wait-online.service NetworkManager-dispatcher.service NetworkManager.service 2>&1 | tee -a "$LOG" || true
    systemctl disable --now wpa_supplicant.service 2>&1 | tee -a "$LOG" || true
    log "apply: starting iwd, systemd-networkd, systemd-resolved"
    systemctl enable --now systemd-resolved.service 2>&1 | tee -a "$LOG" || log "apply: systemd-resolved failed"
    ln -sf ../run/systemd/resolve/stub-resolv.conf /etc/resolv.conf
    systemctl enable --now iwd.service 2>&1 | tee -a "$LOG" || log "apply: iwd failed"
    systemctl enable --now systemd-networkd.socket systemd-networkd.service 2>&1 | tee -a "$LOG" || log "apply: systemd-networkd failed"
    systemctl enable systemd-networkd-wait-online.service 2>&1 | tee -a "$LOG" || true
    local i
    local links
    for i in $(seq 1 45); do
        # Only links networkd configured itself count: Docker bridges are
        # "routable" too, which made the overall state useless here.
        links=$(networkctl list --no-legend --no-pager 2>/dev/null | awk '$4=="routable" && $5=="configured" {print $2}')
        if [[ -n $links ]]; then
            log "apply: online after ${i}s: $(for l in $links; do ip -br -4 addr show dev "$l" 2>/dev/null | awk '{print $1" "$3}'; done | tr '\n' ' ')"
            return 0
        fi
        sleep 1
    done
    log "apply: not routable after 45 s; the rollback timer will restore NetworkManager"
}

cmd_confirm() {
    need_root
    systemctl stop netswitch-rollback.timer 2>/dev/null || true
    systemctl reset-failed netswitch-rollback.service 2>/dev/null || true
    log "confirmed: staying on iwd + systemd-networkd"
}

cmd_rollback() {
    need_root
    log "rollback: restoring NetworkManager"
    systemctl stop netswitch-rollback.timer 2>/dev/null || true
    systemctl disable --now iwd.service systemd-networkd-wait-online.service systemd-networkd.service systemd-networkd.socket 2>&1 | tee -a "$LOG" || true
    if [[ -f $STATE/units.before ]] && grep -q '^systemd-resolved.service enabled' "$STATE/units.before"; then
        log "rollback: systemd-resolved was enabled before; leaving it on"
    else
        systemctl disable --now systemd-resolved.service 2>&1 | tee -a "$LOG" || true
    fi
    if [[ -f $STATE/resolv.before ]]; then
        read -r kind target < "$STATE/resolv.before" || true
        if [[ $kind == link ]]; then ln -sf "$target" /etc/resolv.conf; else cp -a "$STATE/resolv.conf.before" /etc/resolv.conf; fi
    fi
    if [[ -f $STATE/units.before ]] && grep -q '^wpa_supplicant.service enabled' "$STATE/units.before"; then
        systemctl enable --now wpa_supplicant.service 2>&1 | tee -a "$LOG" || true
    fi
    systemctl enable --now NetworkManager.service 2>&1 | tee -a "$LOG"
    systemctl enable NetworkManager-wait-online.service NetworkManager-dispatcher.service 2>&1 | tee -a "$LOG" || true
    log "rollback: done (iwd/networkd configs left in place, inactive)"
}

# networkd hands DHCP-provided NTP servers to systemd-timesyncd only. Enable
# it unless another NTP daemon is in charge.
ensure_ntp() {
    local d
    for d in chronyd.service ntpd.service openntpd.service; do
        if systemctl is-enabled --quiet "$d" 2>/dev/null; then
            log "ntp: $d is enabled; DHCP NTP servers are only used by systemd-timesyncd"
            return 0
        fi
    done
    if ! systemctl is-enabled --quiet systemd-timesyncd.service 2>/dev/null; then
        systemctl enable --now systemd-timesyncd.service 2>&1 | tee -a "$LOG" || log "ntp: could not enable systemd-timesyncd"
        log "ntp: enabled systemd-timesyncd (uses the NTP servers from DHCP)"
    fi
}

cmd_update_config() { # refresh the shipped .network defaults on a switched machine
    need_root
    put "$HERE/etc/systemd/network/20-wired.network" /etc/systemd/network/20-wired.network 644
    put "$HERE/etc/systemd/network/25-wireless.network" /etc/systemd/network/25-wireless.network 644
    ensure_ntp
    if systemctl is-active --quiet systemd-networkd.service; then
        networkctl reload && log "update-config: networkd reloaded"
        local l
        for l in $(networkctl list --no-legend --no-pager 2>/dev/null | awk '$3=="wlan" || ($3=="ether" && $2 ~ /^en/) {print $2}'); do
            networkctl reconfigure "$l" && log "update-config: reconfigured $l"
        done
    fi
}

cmd_status() {
    for s in "${OLD_UNITS[@]}" "${NEW_UNITS[@]}"; do
        printf '%-40s %s / %s\n' "$s" "$(systemctl is-enabled "$s" 2>/dev/null || true)" "$(systemctl is-active "$s" 2>/dev/null || true)"
    done
    echo "rollback timer: $(systemctl is-active netswitch-rollback.timer 2>/dev/null || true)"
    systemctl list-timers netswitch-rollback.timer --no-pager 2>/dev/null | sed -n 2p
    command -v networkctl >/dev/null && networkctl --no-pager 2>/dev/null || true
    command -v iwctl >/dev/null && systemctl is-active --quiet iwd && iwctl station list 2>/dev/null || true
    tail -n 5 "$LOG" 2>/dev/null || true
}

case ${1:-} in
    preflight) cmd_preflight ;;
    install) cmd_install ;;
    switch) cmd_switch "${2:-10}" ;;
    _apply) cmd__apply ;;
    confirm) cmd_confirm ;;
    rollback) cmd_rollback ;;
    status) cmd_status ;;
    update-config) cmd_update_config ;;
    *) sed -n '2,18p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
