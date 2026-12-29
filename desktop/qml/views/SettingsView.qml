import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import StudioFlow
import "../components"

Item {
    id: root

    required property var controller

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.spaceXl
        spacing: Theme.spaceLg

        SectionHeader {
            title: "Settings"
            subtitle: "Configure the FastAPI control-plane endpoint for this workstation."
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.maximumWidth: 640
            implicitHeight: settingsContent.implicitHeight + Theme.spaceXl * 2
            radius: Theme.radiusMd
            color: Theme.surfaceBg
            border.width: 1
            border.color: Theme.borderSubtle

            ColumnLayout {
                id: settingsContent
                anchors.fill: parent
                anchors.margins: Theme.spaceXl
                spacing: Theme.spaceMd

                Text {
                    text: "Backend API Base URL"
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSm
                    font.weight: Font.Medium
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceSm

                    TextField {
                        id: urlInput
                        Layout.fillWidth: true
                        text: root.controller.backendUrl
                        color: Theme.textPrimary
                        placeholderText: "http://127.0.0.1:8000"
                        placeholderTextColor: Theme.textMuted
                        background: Rectangle {
                            radius: Theme.radiusSm
                            color: Theme.surfaceRaised
                            border.width: 1
                            border.color: Theme.borderSubtle
                        }
                    }

                    Button {
                        text: "Apply & Reconnect"
                        onClicked: root.controller.setBackendUrl(urlInput.text)
                        background: Rectangle {
                            radius: Theme.radiusSm
                            color: parent.hovered ? Theme.accentHover : Theme.accent
                        }
                        contentItem: Text {
                            text: parent.text
                            color: "#FFFFFF"
                            font.pixelSize: Theme.fontSm
                            font.weight: Font.DemiBold
                            leftPadding: 14
                            rightPadding: 14
                            topPadding: 8
                            bottomPadding: 8
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    height: 1
                    color: Theme.borderSubtle
                }

                RowLayout {
                    spacing: Theme.spaceMd

                    Text {
                        text: "Connection Status:"
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSm
                    }

                    StatusBadge {
                        status: root.controller.backendConnected ? "connected" : "offline"
                    }

                    Text {
                        visible: root.controller.backendVersion.length > 0
                        text: "API v" + root.controller.backendVersion
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontSm
                    }
                }
            }
        }

        Item {
            Layout.fillHeight: true
        }
    }
}
