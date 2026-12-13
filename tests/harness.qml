import QtQuick
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.iwdnetworkd.backend
import "../package/contents/ui" as UI

Window {
    width: 440
    height: 900
    visible: true
    title: "iwd-networkd harness"
    color: Kirigami.Theme.backgroundColor

    IwdManager { id: iwdManager }
    NetworkdManager { id: networkdManager }

    UI.FullRepresentation {
        anchors.fill: parent
        iwd: iwdManager
        networkd: networkdManager
    }
    Component.onCompleted: iwdManager.scan()
}
