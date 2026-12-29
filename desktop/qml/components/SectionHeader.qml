import QtQuick
import QtQuick.Layouts
import StudioFlow

RowLayout {
    id: root

    property string title: ""
    property string subtitle: ""

    default property alias actions: actionsRow.data

    Layout.fillWidth: true
    spacing: Theme.spaceMd

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2

        Text {
            text: root.title
            color: Theme.textPrimary
            font.pixelSize: Theme.fontXl
            font.weight: Font.Bold
        }

        Text {
            visible: root.subtitle.length > 0
            text: root.subtitle
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSm
        }
    }

    RowLayout {
        id: actionsRow
        spacing: Theme.spaceSm
    }
}
