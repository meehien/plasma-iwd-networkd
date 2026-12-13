import QtQuick
import QtQuick.Layouts

import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.kirigami as Kirigami

import org.iwdnetworkd.backend

PlasmoidItem {
    id: root

    IwdManager {
        id: iwdManager
        onConnected: name => root.wifiJustConnected = name
    }
    NetworkdManager {
        id: networkdManager
    }

    property string wifiJustConnected: ""

    function strengthBucket(s, steps) {
        // steps: list of icon suffixes from weakest to strongest
        const i = Math.min(steps.length - 1, Math.floor(s * steps.length / 101));
        return steps[i];
    }

    readonly property bool wifiConnected: iwdManager.state === "connected"
    readonly property bool wifiConnecting: iwdManager.state === "connecting" || iwdManager.state === "roaming"
                                           || (iwdManager.busyPath !== "" && !wifiConnected)

    Plasmoid.icon: {
        if (networkdManager.wiredConnected)
            return "network-wired-activated";
        if (wifiConnected)
            return "network-wireless-connected-" + strengthBucket(iwdManager.connectedStrength, ["00", "25", "50", "75", "100"]);
        if (wifiConnecting)
            return "network-wireless-acquiring";
        if (iwdManager.available && iwdManager.hasDevice && !iwdManager.wifiEnabled)
            return "network-wireless-off";
        if (iwdManager.available && iwdManager.hasDevice)
            return "network-wireless-disconnected";
        return "network-offline";
    }

    Plasmoid.status: PlasmaCore.Types.ActiveStatus

    toolTipMainText: i18n("Networks")
    toolTipSubText: {
        const lines = [];
        if (!iwdManager.available)
            lines.push(i18n("Wi-Fi: iwd is not running"));
        else if (!iwdManager.wifiEnabled)
            lines.push(i18n("Wi-Fi: off"));
        else if (wifiConnected)
            lines.push(i18n("Wi-Fi: %1 (%2%)", iwdManager.connectedName, iwdManager.connectedStrength));
        else if (wifiConnecting)
            lines.push(i18n("Wi-Fi: connecting…"));
        else
            lines.push(i18n("Wi-Fi: not connected"));

        if (iwdManager.interfaceName !== "" && networkdManager.revision >= 0) {
            const addrs = networkdManager.addressesFor(iwdManager.interfaceName).filter(a => !a.startsWith("fe80"));
            if (wifiConnected && addrs.length > 0)
                lines.push(addrs[0].split(" ")[0]);
        }
        if (networkdManager.wiredConnected)
            lines.push(i18n("Wired: connected"));
        if (!networkdManager.available)
            lines.push(i18n("systemd-networkd is not running"));
        else if (networkdManager.onlineState !== "")
            lines.push(i18n("Online state: %1", networkdManager.onlineState));
        return lines.join("\n");
    }

    switchWidth: Kirigami.Units.gridUnit * 10
    switchHeight: Kirigami.Units.gridUnit * 10

    // Distinct ids: "iwd: iwd" here would bind the property to itself.
    fullRepresentation: FullRepresentation {
        iwd: iwdManager
        networkd: networkdManager
    }

    onExpandedChanged: {
        if (root.expanded) {
            iwdManager.scan();
            networkdManager.refresh();
        } else {
            // Don't leave a prompt hanging when the popup closes.
            if (iwdManager.pendingPassphrasePath !== "")
                iwdManager.cancelPassphrase();
        }
    }

    // A passphrase prompt needs the popup open.
    Connections {
        target: iwdManager
        function onPendingPassphrasePathChanged() {
            if (iwdManager.pendingPassphrasePath !== "")
                root.expanded = true;
        }
    }

    Plasmoid.contextualActions: [
        PlasmaCore.Action {
            text: i18n("Rescan Wi-Fi")
            icon.name: "view-refresh"
            enabled: iwdManager.wifiEnabled
            onTriggered: iwdManager.scan()
        },
        PlasmaCore.Action {
            text: i18n("Wi-Fi enabled")
            checkable: true
            checked: iwdManager.wifiEnabled
            enabled: iwdManager.available && iwdManager.hasDevice
            onTriggered: iwdManager.wifiEnabled = !iwdManager.wifiEnabled
        }
    ]
}
