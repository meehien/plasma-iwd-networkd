# plasma-iwd-networkd

A Plasma 6 system tray applet for **iwd** (Wi-Fi) and **systemd-networkd** (IP):
the equivalent of plasma-nm for machines that don't run NetworkManager.

- Lists visible Wi-Fi networks in iwd's order (connected, then saved, then by signal), with signal and security
- Connect, disconnect, forget, auto-connect on/off, hidden networks, Wi-Fi on/off
- Asks for passphrases inline (the applet registers as iwd's agent)
- **WPA-Enterprise / eduroam:** PEAP and TTLS, CA certificate checking, server domain check, anonymous identity, and credentials either saved or asked at connect time
- Shows systemd-networkd links: state, addresses, gateway, DNS, search domains, NTP servers, `.network` file. Renew a DHCP lease or reconfigure a link
- **IP settings** per Wi-Fi network and for wired: takes everything DHCP offers by default (DNS, search domains, NTP, MTU, host name, time zone, …); choose what to take, set a static address, add DNS/NTP servers and domains
- Tray icon shows wired / Wi-Fi signal / connecting / off / offline

networkd can't scan for or join Wi-Fi networks, so iwd handles that side
(with `EnableNetworkConfiguration=false`), and networkd does addressing,
routing and DNS (via systemd-resolved).

## Install

**Arch Linux** (x86_64, aarch64). The PKGBUILD always builds the latest commit on `main`. It is a `-git` package: run `makepkg -si` again in the same directory to update. It produces two packages:

| Package | What | Install when |
|---|---|---|
| `plasma-iwd-networkd-git` | the tray applet, enterprise helper | always; it installs alongside NetworkManager |
| `plasma-iwd-networkd-nm-compat-git` | **replaces plasma-nm** (`provides=plasma-nm`, see below) | once NetworkManager is gone |

    curl -LO https://raw.githubusercontent.com/meehien/plasma-iwd-networkd/main/arch/PKGBUILD
    makepkg -si          # both packages; pacman offers to remove plasma-nm

While still migrating (NetworkManager and plasma-nm still in use), install only the applet:

    makepkg -s && sudo pacman -U plasma-iwd-networkd-git-0*.pkg.tar.zst

**Other distributions:** you need Qt ≥ 6.6, KF6 (Kirigami, KI18n, KAuth), libplasma ≥ 6.0, extra-cmake-modules and polkit:

    cmake -B build -G Ninja -DCMAKE_INSTALL_PREFIX=/usr -DBUILD_TESTING=OFF
    cmake --build build && sudo cmake --install build

Add `-DBUILD_NM_COMPAT=ON` for the plasma-nm replacement module; it installs to the same path as plasma-nm's, so remove plasma-nm first.

### Replacing plasma-nm

`plasma-meta` and `plasma-welcome` depend on plasma-nm, so without a replacement it can't be removed. `plasma-iwd-networkd-nm-compat-git` provides the part of plasma-nm's QML API (`org.kde.plasma.networkmanagement`) that desktop packages actually use, with the same names, values, icons and wording, computed from iwd + systemd-networkd:

- `NetworkStatus`: `connectivity` (NetworkManager's 0–4 scale), `activeConnections` ("Wi-Fi: Connected to eduroam", …), `networkCheckUrl`, `checkUnknownReason()`
- `ConnectionIcon`: `connectionIcon`, `connectionTooltipIcon`, `connecting`, `connectivity` (adds `-limited` like plasma-nm)
- `Enums`: plasma-nm's enumerations and values

`connectivity` comes from a real check like NetworkManager's: an HTTP probe whenever the network changes and every 5 minutes. A 200 with the expected body means *full*, any other answer means *portal* (captive portal), and no answer means *limited*. The defaults are those of Arch's NetworkManager package. To change or disable them, use `~/.config/plasma-iwd-networkd.ini` or `/etc/xdg/plasma-iwd-networkd.ini`:

    [Connectivity]
    Enabled=true
    Uri=http://ping.archlinux.org/nm-check.txt
    Response=NetworkManager is online
    Interval=300

Not provided: NetworkManager's connection model, `Handler`, cellular, hotspot and the NetworkManager settings pages. Only plasma-nm's own applet and the **mobile and bigscreen shells** use those, and they can't work without NetworkManager (cellular in particular). The package therefore conflicts with `plasma-mobile` and `plasma-bigscreen`.

Then right-click the system tray → Configure System Tray → Entries: set
"Networks (iwd + networkd)" to *Always shown* and, if present, plasma-nm's "Networks" to *Disabled*.

Your user must be in the `wheel` or `netdev` group, because iwd's D-Bus policy only lets those groups talk to it.

## Enterprise networks (eduroam)

iwd can only try an 802.1X network once a provisioning file exists in
`/var/lib/iwd` (see `iwd.network(5)`), and that directory belongs to root.

1. Click **Connect** on an enterprise network. A form opens: method (PEAP/TTLS) and inner method, user name, password, anonymous identity, CA certificate, server domain.
2. On save, a small helper (`iwdnetworkd_provision_helper`, run through KAuth/polkit) writes the file. polkit asks for the admin password once per session (`auth_admin_keep`).
   - The helper takes **fields, not file content**, and validates them itself: no control characters, fixed method names, PEM certificates only.
   - It derives the file name from the SSID the way iwd does, and writes atomically with mode 0600.
3. iwd picks the file up and the applet connects. If you left the user name or password empty, iwd asks for them each time and the applet prompts inline.

CA options:
- **System certificates** (the distribution's bundle): the server domain is then required, otherwise any publicly trusted certificate would be accepted.
- **From file:** a PEM or DER file, embedded in the profile (`[@pem@…]`), so iwd never reads your home directory.
- **Don't verify:** insecure, and the form warns about it.

The anonymous (outer) identity defaults to `anonymous@<realm>` when the user name is `user@realm`.
For eduroam, your institution's settings are usually at <https://cat.eduroam.org>.
"Forget network" removes the profile file (iwd deletes it).

## IP settings

By default every network takes everything its DHCP server and router
advertisements offer: addresses, DNS servers (and encrypted-DNS discovery),
search domains, NTP servers, routes and gateway, MTU, host name, time zone,
SIP servers and the captive-portal URL. systemd-networkd's own defaults leave
out search domains and the time zone; the shipped `.network` files turn them on.
The details of a connection show what was received, including search domains
and NTP servers.

**IP settings…** on a Wi-Fi network (or on a wired link) changes this:

- IPv4 automatic (DHCP) or manual (address/prefix and gateway); IPv6 on or off
- which of the above to take from the network
- DNS servers, search domains (`~domain` for routing-only), NTP servers and MTU of your own, added to the network's (or used alone, when that item is unticked)

Saving writes a `.network` file through the same root helper as enterprise
networks (polkit asks for the admin password once per session):
`/etc/systemd/network/24-wireless-<network>.network`, matched on the SSID, or
`19-wired.network` for all wired (`en*`) links. Both sort before the shipped
defaults, so they win. The helper takes fields only, validates them, generates
the file itself, reloads networkd and reconfigures the link if the network is
in use. **Reset to defaults** removes the file.

NTP servers from DHCP are used by `systemd-timesyncd` only; `netswitch.sh
install` and `update-config` enable it unless chrony or ntpd is in use.

## Moving a machine from NetworkManager

`migration/netswitch.sh` (run as root) switches NetworkManager + wpa_supplicant to iwd + systemd-networkd + systemd-resolved, with an automatic rollback:

    sudo migration/netswitch.sh preflight     # read-only report
    sudo migration/netswitch.sh install       # configs + convert NM Wi-Fi profiles to /var/lib/iwd; services untouched
    sudo netswitch switch 10                  # switch; reverts to NetworkManager after 10 min unless...
    sudo netswitch confirm                    # ...you confirm
    sudo netswitch rollback                   # or go back any time
    sudo migration/netswitch.sh update-config # later: install the current .network defaults and apply them

- **What `install` writes:** the configs in `migration/etc/`. Wi-Fi is matched by type, wired by `en*` only (so Docker and VPN interfaces are left alone), networkd keeps other programs' routes, the DHCP client identifies by MAC address like NetworkManager does, iwd power save is off for iwlwifi, and wait-online uses `--any`.
- **Profile conversion:** PSK and SAE profiles (passphrase or raw key), open and OWE ones, hidden and auto-connect flags, and static IPv4 (as a networkd file matched on the SSID). 802.1X profiles are skipped: set them up again in the applet.
- **Over SSH:** `switch` runs in a transient systemd unit, so it survives the session dropping.

## Development

| Path | What |
|---|---|
| `src/` | C++ QML module `org.iwdnetworkd.backend` (QtDBus): `IwdManager`, `IwdAgent`, `NetworkModel`, `NetworkdManager`, `LinkModel` |
| `src/enterpriseprofile.*` | 802.1X profile generation and validation (Qt Core only, shared with the helper) |
| `src/networkprofile.*` | IP settings: `.network` generation, reading and validation (shared with the helper) |
| `src/helper/` | KAuth helper and polkit actions: 802.1X profiles, IP settings |
| `src/nmcompat/` | `org.kde.plasma.networkmanagement` compatibility module (plasma-nm replacement) and the connectivity probe |
| `package/` | Plasma applet `org.iwdnetworkd.applet` (QML) |
| `tests/enterpriseprofiletest.cpp` | Profile generator and validation tests, including injection attempts |
| `tests/networkprofiletest.cpp` | IP settings: generated files, reading back, validation and injection attempts |
| `tests/backendtest.cpp` | Backend tests against a mock iwd, the **real** systemd-networkd, and the real KAuth helper via polkit |
| `tests/mock_iwd.py` | iwd D-Bus mock (API of iwd 3.12, `doc/*-api.txt`): agent requests, 802.1X provisioning directory |
| `tests/run-tests.sh` | Sets up system bus, networkd on dummy links, a DHCP server (dnsmasq) on a veth pair, polkitd and the mock, then runs the tests as a `wheel` user |
| `tests/uiharness.cpp`, `harness.qml` | Loads the real popup with the real backend, for click-through testing |
| `tests/nmcompattest.cpp`, `http_check_server.py` | Compatibility module: decision logic against plasma-nm's rules, the probe (full/portal/limited), the QML types as plasma-welcome uses them |
| `tests/netswitch-dryrun.sh` | Dry run of the migration script against fixture NetworkManager profiles |
| `tests/Dockerfile` | Arch image with everything needed to build and test |

Run the tests in that container. It needs `NET_ADMIN` and `NET_BROADCAST` so the real networkd can manage dummy links, and the build installed so the KAuth helper and polkit action exist:

    docker build -t plasma-iwd-networkd-dev tests/
    docker run -d --name iwdnet-dev --cap-add NET_ADMIN --cap-add NET_BROADCAST -v "$PWD:/src" plasma-iwd-networkd-dev sleep infinity
    docker exec -u dev iwdnet-dev cmake -S /src -B /tmp/build -G Ninja -DCMAKE_INSTALL_PREFIX=/usr -DBUILD_TESTING=ON -DBUILD_NM_COMPAT=ON
    docker exec -u dev iwdnet-dev cmake --build /tmp/build
    docker exec iwdnet-dev cmake --install /tmp/build
    docker exec iwdnet-dev /src/tests/run-tests.sh /tmp/build

## Limits

- One Wi-Fi device (the first iwd station)
- Enterprise: PEAP and TTLS with password inner methods. No EAP-TLS (client certificates) form yet; hand-written `/var/lib/iwd/*.8021x` files for EAP-TLS still work with the applet's key-passphrase prompt
- Saved networks only show while in range. No access-point or P2P modes
- iwd (as of 3.12) has no Wi-Fi 7 multi-link (MLO) support; 6 GHz works

## License

GPL-2.0-or-later
