import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2

import org.kde.plasma.extras as PlasmaExtras
import org.kde.kirigami as Kirigami

PlasmaExtras.ExpandableListItem {
    id: link

    required property var networkd

    required property int ifindex
    required property string name
    required property string linkType
    required property string kind
    required property string adminState
    required property string operState
    required property string onlineState
    required property var addresses
    required property var gateways
    required property var dns
    required property string networkFile
    required property string ssid
    required property string hwAddress
    required property bool wireless

    readonly property bool up: operState === "routable" || operState === "degraded" || operState === "carrier"

    readonly property string stateText: {
        switch (operState) {
        case "routable": return i18n("Connected");
        case "degraded": return i18n("Connected (local only)");
        case "carrier": return i18n("Link up, no address");
        case "degraded-carrier": return i18n("Link up, degraded");
        case "no-carrier": return i18n("Cable unplugged");
        case "dormant": return i18n("Waiting for authentication");
        case "enslaved": return i18n("Part of a bond/bridge");
        case "off": return i18n("Down");
        }
        return operState;
    }

    icon: {
        if (wireless)
            return up ? "network-wireless-connected-100" : "network-wireless-disconnected";
        if (kind === "wireguard" || kind === "tun" || kind === "tap")
            return "network-vpn";
        if (operState === "routable" || operState === "degraded")
            return "network-wired-activated";
        if (operState === "no-carrier" || operState === "off")
            return "network-wired-disconnected";
        return "network-wired";
    }
    title: wireless && ssid !== "" ? i18n("%1 · %2", name, ssid) : name
    subtitle: {
        const a = addresses.filter(x => !x.startsWith("fe80"));
        let s = stateText;
        if (a.length > 0)
            s += " · " + a[0].split(" ")[0];
        if (adminState === "failed" || adminState === "configuring" || adminState === "unmanaged")
            s += " · " + adminState;
        return s;
    }
    isDefault: operState === "routable"
    defaultActionButtonVisible: false

    contextualActions: [
        QQC2.Action {
            text: i18n("Renew DHCP lease")
            icon.name: "view-refresh"
            enabled: link.adminState !== "unmanaged"
            onTriggered: link.networkd.renew(link.ifindex)
        },
        QQC2.Action {
            text: i18n("Reconfigure (re-read .network)")
            icon.name: "configure"
            enabled: link.adminState !== "unmanaged"
            onTriggered: link.networkd.reconfigure(link.ifindex)
        }
    ]

    customExpandedViewContent: Component {
        DetailsGrid {
            rows: [
                [i18n("State:"), i18n("%1 (%2)", link.operState, link.adminState)],
                [i18n("Online:"), link.onlineState],
                [i18n("Type:"), link.kind !== "" ? i18n("%1 (%2)", link.linkType, link.kind) : link.linkType],
                [i18n("MAC:"), link.hwAddress],
                [i18n("Addresses:"), link.addresses.join("\n")],
                [i18n("Gateway:"), link.gateways.join(", ")],
                [i18n("DNS:"), link.dns.join(", ")],
                [i18n(".network:"), link.networkFile],
            ]
        }
    }
}
