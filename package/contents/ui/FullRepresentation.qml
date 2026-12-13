import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2

import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.extras as PlasmaExtras
import org.kde.kirigami as Kirigami

PlasmaExtras.Representation {
    id: full

    required property var iwd
    required property var networkd

    collapseMarginsHint: true
    focus: true

    Layout.minimumWidth: Kirigami.Units.gridUnit * 18
    Layout.minimumHeight: Kirigami.Units.gridUnit * 16
    Layout.preferredWidth: Kirigami.Units.gridUnit * 22
    Layout.preferredHeight: Kirigami.Units.gridUnit * 26

    header: PlasmaExtras.PlasmoidHeading {
        contentItem: RowLayout {
            spacing: Kirigami.Units.smallSpacing

            PlasmaComponents3.Switch {
                id: wifiSwitch
                text: i18n("Wi-Fi")
                checked: full.iwd.wifiEnabled
                enabled: full.iwd.available && (full.iwd.hasDevice || full.iwd.adapterModel !== "")
                onToggled: full.iwd.wifiEnabled = checked
            }

            Item { Layout.fillWidth: true }

            PlasmaComponents3.BusyIndicator {
                visible: full.iwd.scanning
                Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
                Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
            }
            PlasmaComponents3.ToolButton {
                icon.name: "view-refresh"
                display: QQC2.AbstractButton.IconOnly
                text: i18n("Rescan")
                enabled: full.iwd.wifiEnabled && !full.iwd.scanning
                onClicked: { full.iwd.scan(); full.networkd.refresh(); }
                PlasmaComponents3.ToolTip.text: text
                PlasmaComponents3.ToolTip.visible: hovered
            }
            PlasmaComponents3.ToolButton {
                id: hiddenButton
                icon.name: "list-add"
                display: QQC2.AbstractButton.IconOnly
                text: i18n("Connect to a hidden network…")
                checkable: true
                enabled: full.iwd.wifiEnabled
                PlasmaComponents3.ToolTip.text: text
                PlasmaComponents3.ToolTip.visible: hovered
                onToggled: if (checked) hiddenField.forceActiveFocus()
            }
            PlasmaComponents3.ToolButton {
                icon.name: "view-list-details"
                display: QQC2.AbstractButton.IconOnly
                text: i18n("Show unmanaged interfaces")
                checkable: true
                checked: full.networkd.showUnmanaged
                onToggled: full.networkd.showUnmanaged = checked
                PlasmaComponents3.ToolTip.text: text
                PlasmaComponents3.ToolTip.visible: hovered
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: 0

        Kirigami.InlineMessage {
            id: errorMessage
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            type: Kirigami.MessageType.Error
            text: full.iwd.lastError !== "" ? full.iwd.lastError : full.networkd.lastError
            visible: text !== ""
            actions: [
                Kirigami.Action {
                    icon.name: "dialog-close"
                    text: i18n("Dismiss")
                    displayHint: Kirigami.DisplayHint.IconOnly
                    onTriggered: { full.iwd.clearError(); full.networkd.clearError(); }
                }
            ]
        }

        RowLayout {
            visible: hiddenButton.checked
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            PlasmaComponents3.TextField {
                id: hiddenField
                Layout.fillWidth: true
                placeholderText: i18n("Hidden network name (SSID)")
                onAccepted: hiddenConnect.clicked()
            }
            PlasmaComponents3.Button {
                id: hiddenConnect
                text: i18n("Connect")
                icon.name: "network-connect"
                enabled: hiddenField.text.length > 0
                onClicked: {
                    full.iwd.connectHidden(hiddenField.text);
                    hiddenField.clear();
                    hiddenButton.checked = false;
                }
            }
        }

        PlasmaComponents3.ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            PlasmaComponents3.ScrollBar.horizontal.policy: PlasmaComponents3.ScrollBar.AlwaysOff

            contentItem: Flickable {
                contentHeight: column.implicitHeight
                contentWidth: width
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                ColumnLayout {
                    id: column
                    width: parent.width
                    spacing: 0

                    PlasmaExtras.ListSectionHeader {
                        Layout.fillWidth: true
                        text: i18n("Interfaces (systemd-networkd)")
                        visible: full.networkd.available && linkList.count > 0
                    }
                    ListView {
                        id: linkList
                        Layout.fillWidth: true
                        Layout.preferredHeight: contentHeight
                        interactive: false
                        model: full.networkd.links
                        highlight: PlasmaExtras.Highlight {}
                        highlightMoveDuration: 0
                        highlightResizeDuration: 0
                        currentIndex: -1
                        delegate: LinkDelegate {
                            networkd: full.networkd
                            width: ListView.view.width
                        }
                    }
                    PlasmaComponents3.Label {
                        Layout.fillWidth: true
                        Layout.margins: Kirigami.Units.largeSpacing
                        visible: !full.networkd.available
                        text: i18n("systemd-networkd is not running.")
                        wrapMode: Text.WordWrap
                        opacity: 0.7
                    }

                    PlasmaExtras.ListSectionHeader {
                        Layout.fillWidth: true
                        text: full.iwd.interfaceName !== ""
                              ? i18n("Wi-Fi networks (%1)", full.iwd.interfaceName)
                              : i18n("Wi-Fi networks")
                    }
                    ListView {
                        id: wifiList
                        Layout.fillWidth: true
                        Layout.preferredHeight: contentHeight
                        interactive: false
                        model: full.iwd.wifiEnabled ? full.iwd.networks : null
                        highlight: PlasmaExtras.Highlight {}
                        highlightMoveDuration: 0
                        highlightResizeDuration: 0
                        currentIndex: -1
                        delegate: WifiDelegate {
                            iwd: full.iwd
                            networkd: full.networkd
                            width: ListView.view.width
                        }
                    }
                    PlasmaExtras.PlaceholderMessage {
                        Layout.fillWidth: true
                        Layout.margins: Kirigami.Units.gridUnit
                        visible: wifiList.count === 0
                        iconName: !full.iwd.available || !full.iwd.wifiEnabled ? "network-wireless-off" : "network-wireless-disconnected"
                        text: {
                            if (!full.iwd.available)
                                return i18n("iwd is not running");
                            if (!full.iwd.hasDevice && full.iwd.adapterModel === "")
                                return i18n("No Wi-Fi adapter");
                            if (!full.iwd.wifiEnabled)
                                return i18n("Wi-Fi is off");
                            return full.iwd.scanning ? i18n("Scanning…") : i18n("No networks found");
                        }
                    }
                }
            }
        }
    }
}
