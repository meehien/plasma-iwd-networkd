import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2

import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.extras as PlasmaExtras
import org.kde.kirigami as Kirigami

PlasmaExtras.ExpandableListItem {
    id: wifi

    required property var iwd
    required property var networkd

    required property string path
    required property string name
    required property string securityType
    required property bool secured
    required property int signalDbm
    required property int strength
    required property bool connected
    required property bool known
    required property bool autoConnect
    required property string lastConnected

    // iwd is waiting for a secret for this network
    readonly property bool askingPassphrase: iwd.pendingPassphrasePath === path
    readonly property string requestKind: askingPassphrase ? iwd.pendingRequestKind : ""
    readonly property bool fullyConnected: connected && iwd.state === "connected"
    readonly property bool connecting: !fullyConnected && (iwd.busyPath === path || connected)
    readonly property bool enterprise: securityType === "8021x"
    readonly property bool saving: iwd.provisioningPath === path
    property bool showEnterpriseForm: false
    property bool showIpForm: false

    readonly property string securityText: {
        switch (securityType) {
        case "open": return i18n("Open");
        case "psk": return i18n("WPA/WPA2/WPA3 Personal");
        case "8021x": return i18n("Enterprise (802.1X)");
        case "wep": return i18n("WEP (unsupported)");
        }
        return securityType;
    }

    readonly property var ipInfo: fullyConnected && networkd.revision >= 0 ? networkd.linkFor(iwd.interfaceName) : ({})

    icon: {
        const steps = ["0", "20", "40", "60", "80", "100"];
        const b = steps[Math.min(5, Math.floor(strength * 6 / 101))];
        return "network-wireless-" + b + (secured ? "-locked" : "");
    }
    title: name
    subtitle: {
        if (saving)
            return i18n("Saving settings…");
        switch (requestKind) {
        case "passphrase": return i18n("Passphrase required");
        case "userpass": return i18n("User name and password required");
        case "password": return i18n("Password required");
        case "keypass": return i18n("Key passphrase required");
        }
        if (connecting)
            return i18n("Connecting…");
        if (fullyConnected) {
            const a = (ipInfo.addresses || []).filter(x => !x.startsWith("fe80"));
            return a.length > 0 ? i18n("Connected · %1", a[0].split(" ")[0]) : i18n("Connected");
        }
        if (enterprise && !known)
            return i18n("%1 · not set up", securityText);
        return known ? i18n("Saved · %1", securityText) : securityText;
    }
    isBusy: (connecting && !askingPassphrase) || saving
    isDefault: fullyConnected
    showDefaultActionButtonWhenBusy: true

    defaultActionButtonAction: QQC2.Action {
        readonly property bool disconnect: wifi.fullyConnected || wifi.connecting
        readonly property bool setUp: wifi.enterprise && !wifi.known && !disconnect
        // While connecting (incl. a credentials prompt) this cancels the attempt.
        text: wifi.fullyConnected ? i18n("Disconnect") : wifi.connecting ? i18n("Cancel") : i18n("Connect")
        icon.name: wifi.fullyConnected ? "network-disconnect" : wifi.connecting ? "dialog-cancel" : "network-connect"
        enabled: !wifi.saving
        onTriggered: {
            if (disconnect) {
                if (wifi.askingPassphrase)
                    wifi.iwd.cancelPassphrase();
                wifi.iwd.disconnectNetwork();
            } else if (setUp) {
                // iwd needs a provisioning file before it can try an 802.1X network
                wifi.openEnterpriseForm();
            } else {
                wifi.iwd.connectNetwork(wifi.path);
            }
        }
    }

    contextualActions: [
        QQC2.Action {
            text: i18n("Connect automatically")
            icon.name: "chronometer-start"
            checkable: true
            checked: wifi.autoConnect
            enabled: wifi.known
            onTriggered: wifi.iwd.setAutoConnect(wifi.path, checked)
        },
        QQC2.Action {
            text: wifi.known ? i18n("Edit enterprise settings…") : i18n("Set up enterprise network…")
            icon.name: "configure"
            enabled: wifi.enterprise && !wifi.saving
            onTriggered: wifi.openEnterpriseForm()
        },
        QQC2.Action {
            text: i18n("IP settings…")
            icon.name: "preferences-system-network"
            onTriggered: wifi.openIpForm()
        },
        QQC2.Action {
            text: i18n("Forget network")
            icon.name: "edit-delete-remove"
            enabled: wifi.known
            onTriggered: wifi.iwd.forget(wifi.path)
        }
    ]

    customExpandedViewContent: Component {
        ColumnLayout {
            id: content
            spacing: Kirigami.Units.smallSpacing

            function focusPrompt() {
                const field = wifi.requestKind === "userpass" ? userField : secretField;
                field.forceActiveFocus(Qt.OtherFocusReason);
                focusGuard.restart();
            }
            function submit() {
                if (!secretField.valid || (wifi.requestKind === "userpass" && userField.text.trim() === ""))
                    return;
                if (wifi.requestKind === "passphrase" || wifi.requestKind === "keypass")
                    wifi.iwd.providePassphrase(secretField.text);
                else
                    wifi.iwd.provideCredentials(userField.text.trim(), secretField.text);
                secretField.clear();
                userField.clear();
                wifi.parkFocus();
            }
            // iwd moves the network being connected to the top of the list; the
            // row then slides away from the pointer, ExpandableListItem resets
            // ListView.currentIndex and the field loses focus. Re-assert focus
            // while the list settles.
            Timer {
                id: focusGuard
                interval: 1500
            }
            Connections {
                target: wifi.Window.window
                function onActiveFocusItemChanged() {
                    if (focusGuard.running && wifi.askingPassphrase && !userField.activeFocus && !secretField.activeFocus)
                        Qt.callLater(content.focusPrompt);
                }
            }
            Component.onCompleted: if (wifi.askingPassphrase) Qt.callLater(focusPrompt)

            ColumnLayout {
                visible: wifi.askingPassphrase
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                PlasmaComponents3.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: {
                        switch (wifi.requestKind) {
                        case "userpass": return i18n("Sign in to “%1”:", wifi.name);
                        case "password": return i18n("Password for %1 on “%2”:", wifi.iwd.pendingUser, wifi.name);
                        case "keypass": return i18n("Passphrase for the client key of “%1”:", wifi.name);
                        }
                        return i18n("Enter the passphrase for “%1”:", wifi.name);
                    }
                }
                // TextInput leaves Return unaccepted after emitting accepted(), and
                // ExpandableListItem would then run the row's default action
                // ("Cancel"), so the fields take the key themselves.
                PlasmaComponents3.TextField {
                    id: userField
                    visible: wifi.requestKind === "userpass"
                    Layout.fillWidth: true
                    placeholderText: i18n("User name (e.g. user@institution.ac.uk)")
                    Keys.onReturnPressed: event => { event.accepted = true; secretField.forceActiveFocus(); }
                    Keys.onEnterPressed: event => { event.accepted = true; secretField.forceActiveFocus(); }
                }
                RowLayout {
                    Layout.fillWidth: true
                    PlasmaExtras.PasswordField {
                        id: secretField
                        Layout.fillWidth: true
                        // WPA passphrases are 8-63 characters, or 64 hex digits
                        readonly property bool valid: wifi.requestKind === "passphrase" ? (text.length >= 8 && text.length <= 64) : text.length > 0
                        Keys.onReturnPressed: event => { event.accepted = true; content.submit(); }
                        Keys.onEnterPressed: event => { event.accepted = true; content.submit(); }
                    }
                    PlasmaComponents3.Button {
                        text: i18n("Connect")
                        icon.name: "network-connect"
                        enabled: secretField.valid && (wifi.requestKind !== "userpass" || userField.text.trim() !== "")
                        onClicked: content.submit()
                    }
                    PlasmaComponents3.ToolButton {
                        icon.name: "dialog-cancel"
                        display: QQC2.AbstractButton.IconOnly
                        text: i18n("Cancel")
                        onClicked: {
                            wifi.iwd.cancelPassphrase();
                            wifi.parkFocus();
                        }
                    }
                }
            }

            Loader {
                Layout.fillWidth: true
                active: wifi.showEnterpriseForm
                visible: active
                sourceComponent: EnterpriseForm {
                    iwd: wifi.iwd
                    networkPath: wifi.path
                    ssid: wifi.name
                    editing: wifi.known
                    onFinished: wifi.showEnterpriseForm = false
                }
            }

            Loader {
                Layout.fillWidth: true
                active: wifi.showIpForm && !wifi.showEnterpriseForm
                visible: active
                sourceComponent: IpSettingsForm {
                    networkd: wifi.networkd
                    target: "wifi"
                    ssid: wifi.name
                    ifname: wifi.connected ? wifi.iwd.interfaceName : ""
                    onFinished: wifi.showIpForm = false
                }
            }

            DetailsGrid {
                Layout.fillWidth: true
                visible: !wifi.showEnterpriseForm && !wifi.showIpForm
                rows: [
                    [i18n("Security:"), wifi.securityText],
                    [i18n("Signal:"), i18n("%1 dBm (%2%)", wifi.signalDbm, wifi.strength)],
                    [i18n("Last connected:"), wifi.lastConnected !== "" ? new Date(wifi.lastConnected).toLocaleString(Qt.locale(), Locale.ShortFormat) : ""],
                    [i18n("Addresses:"), (wifi.ipInfo.addresses || []).join("\n")],
                    [i18n("Gateway:"), (wifi.ipInfo.gateways || []).join(", ")],
                    [i18n("DNS:"), (wifi.ipInfo.dns || []).join(", ")],
                    [i18n("Search domains:"), (wifi.ipInfo.domains || []).join(", ")],
                    [i18n("NTP:"), (wifi.ipInfo.ntp || []).join(", ")],
                ]
            }
        }
    }

    function openEnterpriseForm() {
        showIpForm = false;
        showEnterpriseForm = true;
        expand();
    }

    function openIpForm() {
        showEnterpriseForm = false;
        showIpForm = true;
        expand();
    }

    // When a prompt closes, keep focus off the row's actions so a stray
    // Enter cannot trigger "Forget network" or "Disconnect".
    function parkFocus() {
        ListView.view.currentIndex = -1;
        ListView.view.forceActiveFocus(Qt.OtherFocusReason);
    }

    onAskingPassphraseChanged: {
        if (askingPassphrase) {
            showEnterpriseForm = false;
            showIpForm = false;
            expand();
            // The fields may only exist once the expanded view is loaded.
            Qt.callLater(() => wifi.customExpandedViewContentItem?.focusPrompt());
        }
    }
}
