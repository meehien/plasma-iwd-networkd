import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2

import org.kde.plasma.components as PlasmaComponents3
import org.kde.kirigami as Kirigami

// IP settings for one Wi-Fi network (target "wifi", matched on its SSID) or
// for wired Ethernet ("wired"): what to take from DHCP and router
// advertisements, and addresses or servers of your own. Saving writes a
// systemd-networkd .network file through the root helper and, when the
// network is in use (ifname), applies it at once.
ColumnLayout {
    id: form

    required property var networkd
    required property string target
    property string ssid: ""
    property string ifname: ""

    signal finished()

    spacing: Kirigami.Units.smallSpacing

    property var current: networkd.ipSettings(target, ssid)
    property bool saveRequested: false

    readonly property var settings: ({
        target: form.target,
        ssid: form.ssid,
        ipv4: ipv4Box.currentValue,
        address: addressField.text.trim(),
        gateway: gatewayField.text.trim(),
        ipv6: ipv6Box.checked,
        useDns: useDns.checked,
        useDomains: useDomains.checked,
        useNtp: useNtp.checked,
        useRoutes: useRoutes.checked,
        useMtu: useMtu.checked,
        useHostname: useHostname.checked,
        useTimezone: useTimezone.checked,
        useSip: useSip.checked,
        useCaptivePortal: useCaptivePortal.checked,
        dns: dnsField.text,
        domains: domainsField.text,
        ntp: ntpField.text,
        mtu: mtuField.text.trim() === "" ? 0 : parseInt(mtuField.text, 10),
    })
    readonly property string problem: networkd.validateIpSettings(settings)

    function save() {
        if (problem !== "" || networkd.savingSettings)
            return;
        saveRequested = true;
        networkd.saveIpSettings(settings, ifname);
    }
    function reset() {
        if (networkd.savingSettings)
            return;
        saveRequested = true;
        networkd.resetIpSettings(target, ssid, ifname);
    }

    Connections {
        target: form.networkd
        function onIpSettingsDone(ok) {
            if (!form.saveRequested)
                return;
            form.saveRequested = false;
            if (ok)
                form.finished();
        }
    }

    PlasmaComponents3.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        font: Kirigami.Theme.smallFont
        opacity: 0.8
        text: {
            const defaults = form.current.file || "systemd-networkd";
            if (form.target === "wired")
                return form.current.custom
                    ? i18n("Wired connections use their own settings (%1).", form.current.ownFile)
                    : i18n("Wired connections use the defaults (%1). Saving creates %2.", defaults, form.current.ownFile);
            return form.current.custom
                ? i18n("“%1” uses its own settings (%2).", form.ssid, form.current.ownFile)
                : i18n("“%1” uses the defaults (%2). Saving creates %3.", form.ssid, defaults, form.current.ownFile);
        }
    }

    GridLayout {
        Layout.fillWidth: true
        columns: 2
        columnSpacing: Kirigami.Units.smallSpacing
        rowSpacing: Kirigami.Units.smallSpacing

        PlasmaComponents3.Label { text: i18n("IPv4:"); Layout.alignment: Qt.AlignRight }
        PlasmaComponents3.ComboBox {
            id: ipv4Box
            Layout.fillWidth: true
            textRole: "text"
            valueRole: "value"
            model: [{text: i18n("Automatic (DHCP)"), value: "dhcp"}, {text: i18n("Manual"), value: "manual"}]
            Component.onCompleted: currentIndex = indexOfValue(form.current.ipv4)
        }

        PlasmaComponents3.Label { text: i18n("Address:"); Layout.alignment: Qt.AlignRight; visible: addressField.visible }
        PlasmaComponents3.TextField {
            id: addressField
            Layout.fillWidth: true
            visible: ipv4Box.currentValue === "manual"
            placeholderText: i18n("192.168.1.20/24")
            text: form.current.address
            Keys.onReturnPressed: event => { event.accepted = true; form.save(); }
        }
        PlasmaComponents3.Label { text: i18n("Gateway:"); Layout.alignment: Qt.AlignRight; visible: gatewayField.visible }
        PlasmaComponents3.TextField {
            id: gatewayField
            Layout.fillWidth: true
            visible: ipv4Box.currentValue === "manual"
            placeholderText: i18n("192.168.1.1")
            text: form.current.gateway
            Keys.onReturnPressed: event => { event.accepted = true; form.save(); }
        }

        PlasmaComponents3.Label { text: i18n("IPv6:"); Layout.alignment: Qt.AlignRight }
        PlasmaComponents3.CheckBox {
            id: ipv6Box
            text: i18n("Automatic (router advertisements, DHCPv6)")
            checked: form.current.ipv6
        }

        PlasmaComponents3.Label { text: i18n("From the network:"); Layout.alignment: Qt.AlignRight | Qt.AlignTop; Layout.topMargin: Kirigami.Units.smallSpacing }
        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: Kirigami.Units.largeSpacing
            rowSpacing: 0
            PlasmaComponents3.CheckBox { id: useDns; text: i18n("DNS servers"); checked: form.current.useDns }
            PlasmaComponents3.CheckBox { id: useDomains; text: i18n("Search domains"); checked: form.current.useDomains }
            PlasmaComponents3.CheckBox { id: useNtp; text: i18n("NTP servers"); checked: form.current.useNtp }
            PlasmaComponents3.CheckBox { id: useRoutes; text: i18n("Routes and gateway"); checked: form.current.useRoutes }
            PlasmaComponents3.CheckBox { id: useMtu; text: i18n("MTU"); checked: form.current.useMtu }
            PlasmaComponents3.CheckBox { id: useHostname; text: i18n("Host name"); checked: form.current.useHostname }
            PlasmaComponents3.CheckBox { id: useTimezone; text: i18n("Time zone"); checked: form.current.useTimezone }
            PlasmaComponents3.CheckBox { id: useSip; text: i18n("SIP servers"); checked: form.current.useSip }
            PlasmaComponents3.CheckBox { id: useCaptivePortal; text: i18n("Captive portal"); checked: form.current.useCaptivePortal }
        }

        PlasmaComponents3.Label { text: i18n("DNS servers:"); Layout.alignment: Qt.AlignRight }
        PlasmaComponents3.TextField {
            id: dnsField
            Layout.fillWidth: true
            placeholderText: useDns.checked ? i18n("Extra, e.g. 9.9.9.9 2620:fe::fe") : i18n("e.g. 9.9.9.9 2620:fe::fe")
            text: (form.current.dns || []).join(" ")
            Keys.onReturnPressed: event => { event.accepted = true; form.save(); }
        }
        PlasmaComponents3.Label { text: i18n("Search domains:"); Layout.alignment: Qt.AlignRight }
        PlasmaComponents3.TextField {
            id: domainsField
            Layout.fillWidth: true
            placeholderText: i18n("e.g. corp.example ~internal")
            text: (form.current.domains || []).join(" ")
            Keys.onReturnPressed: event => { event.accepted = true; form.save(); }
        }
        PlasmaComponents3.Label { text: i18n("NTP servers:"); Layout.alignment: Qt.AlignRight }
        PlasmaComponents3.TextField {
            id: ntpField
            Layout.fillWidth: true
            placeholderText: i18n("e.g. time.cloudflare.com")
            text: (form.current.ntp || []).join(" ")
            Keys.onReturnPressed: event => { event.accepted = true; form.save(); }
        }
        PlasmaComponents3.Label { text: i18n("MTU:"); Layout.alignment: Qt.AlignRight }
        PlasmaComponents3.TextField {
            id: mtuField
            Layout.fillWidth: true
            placeholderText: useMtu.checked ? i18n("From the network") : i18n("Default (1500)")
            text: form.current.mtu > 0 ? String(form.current.mtu) : ""
            validator: IntValidator { bottom: 0; top: 9216 }
            Keys.onReturnPressed: event => { event.accepted = true; form.save(); }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        PlasmaComponents3.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.neutralTextColor
            text: form.problem
        }
        PlasmaComponents3.Button {
            text: i18n("Reset to defaults")
            icon.name: "edit-undo"
            visible: form.current.custom
            enabled: !form.networkd.savingSettings
            onClicked: form.reset()
        }
        PlasmaComponents3.Button {
            text: i18n("Cancel")
            icon.name: "dialog-cancel"
            onClicked: form.finished()
        }
        PlasmaComponents3.Button {
            text: i18n("Save")
            icon.name: "document-save"
            enabled: form.problem === "" && !form.networkd.savingSettings
            onClicked: form.save()
        }
    }
}
