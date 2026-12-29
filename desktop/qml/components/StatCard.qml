import QtQuick
import QtQuick.Layouts
import StudioFlow

Rectangle {
    id: root

    property string label: ""
    property string value: "0"
    property color accentColor: Theme.accent

    implicitHeight: 82
    radius: Theme.radiusMd
    color: Theme.surfaceBg
    border.width: 1
    border.color: Theme.borderSubtle

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.spaceLg
        spacing: Theme.spaceXs

        Text {
            text: root.label.toUpperCase()
            color: Theme.textMuted
            font.pixelSize: Theme.fontXs
            font.letterSpacing: 0.6
        }

        RowLayout {
            spacing: Theme.spaceSm

            Rectangle {
                width: 8
                height: 8
                radius: 4
                color: root.accentColor
            }

            Text {
                text: root.value
                color: Theme.textPrimary
                font.pixelSize: Theme.fontXl
                font.weight: Font.Bold
            }
        }
    }
}
