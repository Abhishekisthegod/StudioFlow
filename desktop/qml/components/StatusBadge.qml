import QtQuick
import StudioFlow

Rectangle {
    id: root

    property string status: ""

    readonly property color badgeColor: {
        const s = status.toLowerCase()
        if (s === "active" || s === "ready" || s === "completed" || s === "connected") {
            return Theme.success
        }
        if (s === "queued" || s === "pending" || s === "on_hold") {
            return Theme.warning
        }
        if (s === "running") {
            return Theme.info
        }
        if (s === "failed" || s === "cancelled" || s === "offline") {
            return Theme.danger
        }
        return Theme.textMuted
    }

    implicitWidth: label.implicitWidth + 16
    implicitHeight: 22
    radius: 11
    color: Qt.rgba(badgeColor.r, badgeColor.g, badgeColor.b, 0.16)
    border.width: 1
    border.color: Qt.rgba(badgeColor.r, badgeColor.g, badgeColor.b, 0.45)

    Text {
        id: label
        anchors.centerIn: parent
        text: root.status.replace(/_/g, " ")
        color: root.badgeColor
        font.pixelSize: Theme.fontXs
        font.weight: Font.Medium
    }
}
