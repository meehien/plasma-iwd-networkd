import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC2
import QtQuick.Dialogs as Dialogs

import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.extras as PlasmaExtras
import org.kde.kirigami as Kirigami

// 802.1X settings (PEAP/TTLS) for one network. Saving goes through the root
// helper (polkit asks for the admin password) and then connects.
ColumnLayout {
    id: form

    required property var iwd
    required property string networkPath
    required property string ssid
    property bool editing: false

    signal finished()

    spacing: Kirigami.Units.smallSpacing

    property string caPem: ""
    property string caSummary: ""
    property string caError: ""
    property bool saveRequested: false

    readonly property var settings: ({
        method: methodBox.currentValue,
        phase2: phase2Box.currentValue,
        identity: userField.text.trim(),
        password: passwordField.text,
        anonymousIdentity: anonField.text.trim(),
        caMode: caBox.currentValue,
        caPem: caPem,
        domainMask: domainField.text.trim(),
        autoConnect: autoBox.checked,
    })
    readonly property string problem: iwd.validateEnterprise(networkPath, settings)

    function save() {
        if (problem !== "" || iwd.provisioningPath !== "")
            return;
        saveRequested = true;
        iwd.saveEnterprise(networkPath, settings);
    }

    // Close once the helper wrote the profile; keep the form on errors so nothing is retyped.
    Connections {
        target: form.iwd
        function onProvisioningChanged() {
            if (form.saveRequested && form.iwd.provisioningPath === "") {
                form.saveRequested = false;
                if (form.iwd.lastError === "")
                    form.finished();
            }
        }
    }

    PlasmaComponents3.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        font: Kirigami.Theme.smallFont
        opacity: 0.8
        text: form.editing
              ? i18n("Saving replaces the stored settings for “%1”.", form.ssid)
              : i18n("For eduroam, the method, server domain and CA certificate are on your institution's IT pages or at cat.eduroam.org.")
    }

    GridLayout {
        Layout.fillWidth: true
        columns: 2
        columnSpacing: Kirigami.Units.smallSpacing
        rowSpacing: Kirigami.Units.smallSpacing

        PlasmaComponents3.Label { text: i18n("Method:"); Layout.alignment: Qt.AlignRight }
        RowLayout {
            Layout.fillWidth: true
            PlasmaComponents3.ComboBox {
                id: methodBox
                Layout.fillWidth: true
                textRole: "text"
                valueRole: "value"
                model: [{text: "PEAP", value: "PEAP"}, {text: "TTLS", value: "TTLS"}]
            }
            PlasmaComponents3.ComboBox {
                id: phase2Box
                Layout.fillWidth: true
                textRole: "text"
                valueRole: "value"
                model: form.iwd.phase2Methods(methodBox.currentValue ?? "PEAP").map(m => ({
                    value: m,
                    text: m.replace("Tunneled-", "").replace("MSCHAPV2", "MSCHAPv2")
                }))
            }
        }

        PlasmaComponents3.Label { text: i18n("User name:"); Layout.alignment: Qt.AlignRight }
        PlasmaComponents3.TextField {
            id: userField
            Layout.fillWidth: true
            placeholderText: i18n("user@institution.ac.uk")
            Keys.onReturnPressed: event => { event.accepted = true; form.save(); }
            Keys.onEnterPressed: event => { event.accepted = true; form.save(); }
            Component.onCompleted: forceActiveFocus()
        }

        PlasmaComponents3.Label { text: i18n("Password:"); Layout.alignment: Qt.AlignRight }
        PlasmaExtras.PasswordField {
            id: passwordField
            Layout.fillWidth: true
            placeholderText: i18n("Ask when connecting")
            Keys.onReturnPressed: event => { event.accepted = true; form.save(); }
            Keys.onEnterPressed: event => { event.accepted = true; form.save(); }
        }

        PlasmaComponents3.Label { text: i18n("Anonymous identity:"); Layout.alignment: Qt.AlignRight }
        PlasmaComponents3.TextField {
            id: anonField
            Layout.fillWidth: true
            readonly property string derived: {
                const u = userField.text.trim();
                const at = u.indexOf("@");
                return at >= 0 ? "anonymous" + u.slice(at) : u;
            }
            placeholderText: derived !== "" ? derived : i18n("optional")
            Keys.onReturnPressed: event => { event.accepted = true; form.save(); }
            Keys.onEnterPressed: event => { event.accepted = true; form.save(); }
        }

        PlasmaComponents3.Label { text: i18n("CA certificate:"); Layout.alignment: Qt.AlignRight }
        RowLayout {
            Layout.fillWidth: true
            PlasmaComponents3.ComboBox {
                id: caBox
                Layout.fillWidth: true
                textRole: "text"
                valueRole: "value"
                model: (form.iwd.hasSystemCaBundle() ? [{text: i18n("System certificates"), value: "system"}] : []).concat([
                    {text: i18n("From file…"), value: "pem"},
                    {text: i18n("Don't verify (insecure)"), value: "none"}])
                onActivated: if (currentValue === "pem" && form.caPem === "") fileDialog.open()
            }
            PlasmaComponents3.Button {
                visible: caBox.currentValue === "pem"
                icon.name: "document-open"
                text: i18n("Choose…")
                onClicked: fileDialog.open()
            }
        }

        Item { width: 1; height: 1; visible: caLabel.visible }
        PlasmaComponents3.Label {
            id: caLabel
            Layout.fillWidth: true
            visible: caBox.currentValue === "pem" && (form.caSummary !== "" || form.caError !== "")
            wrapMode: Text.WordWrap
            font: Kirigami.Theme.smallFont
            color: form.caError !== "" ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor
            text: form.caError !== "" ? form.caError : i18n("Using: %1", form.caSummary)
        }

        PlasmaComponents3.Label { text: i18n("Server domain:"); Layout.alignment: Qt.AlignRight }
        PlasmaComponents3.TextField {
            id: domainField
            Layout.fillWidth: true
            placeholderText: caBox.currentValue === "system" ? i18n("required, e.g. radius.example.ac.uk") : i18n("recommended, e.g. radius.example.ac.uk")
            Keys.onReturnPressed: event => { event.accepted = true; form.save(); }
            Keys.onEnterPressed: event => { event.accepted = true; form.save(); }
        }

        Item { width: 1; height: 1 }
        PlasmaComponents3.CheckBox {
            id: autoBox
            text: i18n("Connect automatically")
            checked: true
        }
    }

    Kirigami.InlineMessage {
        Layout.fillWidth: true
        type: Kirigami.MessageType.Warning
        visible: caBox.currentValue === "none"
        text: i18n("Without server verification, anyone running a fake “%1” access point can capture your password.", form.ssid)
    }

    RowLayout {
        Layout.fillWidth: true
        PlasmaComponents3.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.neutralTextColor
            // Hide the "required" nags until the user has started filling in the form.
            visible: form.problem !== "" && (userField.text !== "" || domainField.text !== "" || caBox.currentValue !== "system")
            text: form.problem
        }
        Item { Layout.fillWidth: true }
        PlasmaComponents3.Button {
            text: i18n("Cancel")
            icon.name: "dialog-cancel"
            onClicked: form.finished()
        }
        PlasmaComponents3.Button {
            text: form.editing ? i18n("Save") : i18n("Save and connect")
            icon.name: "document-save"
            enabled: form.problem === "" && form.iwd.provisioningPath === ""
            onClicked: form.save()
        }
    }

    Dialogs.FileDialog {
        id: fileDialog
        title: i18n("CA certificate for “%1”", form.ssid)
        nameFilters: [i18n("Certificates (*.pem *.crt *.cer *.der)"), i18n("All files (*)")]
        onAccepted: {
            const r = form.iwd.readCertificate(selectedFile);
            form.caError = r.error ?? "";
            form.caPem = r.pem ?? "";
            form.caSummary = r.summary ?? "";
        }
    }
}
