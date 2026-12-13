import QtQuick
import QtQuick.Layouts

import org.kde.plasma.components as PlasmaComponents3
import org.kde.kirigami as Kirigami

// Two-column label/value list; rows with an empty value are skipped.
GridLayout {
    id: grid
    property var rows: [] // [[label, value], ...]

    columns: 2
    columnSpacing: Kirigami.Units.largeSpacing
    rowSpacing: Kirigami.Units.smallSpacing / 2

    Repeater {
        model: grid.rows.filter(r => r[1] !== undefined && r[1] !== "")
        delegate: PlasmaComponents3.Label {
            required property var modelData
            required property int index
            Layout.row: index
            Layout.column: 0
            Layout.alignment: Qt.AlignTop | Qt.AlignRight
            text: modelData[0]
            opacity: 0.7
            font: Kirigami.Theme.smallFont
        }
    }
    Repeater {
        model: grid.rows.filter(r => r[1] !== undefined && r[1] !== "")
        delegate: PlasmaComponents3.Label {
            required property var modelData
            required property int index
            Layout.row: index
            Layout.column: 1
            Layout.fillWidth: true
            text: modelData[1]
            wrapMode: Text.WrapAnywhere
            textFormat: Text.PlainText
            font: Kirigami.Theme.smallFont
        }
    }
}
