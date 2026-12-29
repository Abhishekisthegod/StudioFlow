import QtQuick
import QtQuick.Controls
import StudioFlow

Button {
    id: control

    property bool active: false
    property string badgeText: ""

    implicitHeight: 40
    leftPadding: Theme.spaceMd
    rightPadding: Theme.spaceMd
    hoverEnabled: true

    background: Rectangle {
        radius: Theme.radiusSm
        color: control.active
            ? "#1F2B42"
            : (control.hovered ? Theme.surfaceBg : "transparent")
        border.width: control.active ? 1 : 0
        border.color: control.active ? "#2F4F86" : "transparent"
    }

    contentItem: Row {
        spacing: Theme.spaceSm

        Rectangle {
            width: 3
            height: 18
            radius: 2
            anchors.verticalCenter: parent.verticalCenter
            color: control.active ? Theme.accent : "transparent"
        }

        Text {
            text: control.text
            color: control.active ? Theme.textPrimary : Theme.textSecondary
            font.pixelSize: Theme.fontMd
            font.weight: control.active ? Font.DemiBold : Font.Normal
            anchors.verticalCenter: parent.verticalCenter
            width: control.badgeText.length > 0 ? control.width - 72 : control.width - 36
            elide: Text.ElideRight
        }

        Rectangle {
            visible: control.badgeText.length > 0
            anchors.verticalCenter: parent.verticalCenter
            radius: 9
            color: Theme.surfaceRaised
            implicitWidth: Math.max(22, badgeLabel.implicitWidth + 10)
            implicitHeight: 18

            Text {
                id: badgeLabel
                anchors.centerIn: parent
                text: control.badgeText
                color: Theme.textSecondary
                font.pixelSize: Theme.fontXs
            }
        }
    }
}
