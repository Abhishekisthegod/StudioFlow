import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import StudioFlow
import "components"
import "views"

ApplicationWindow {
    id: root

    required property var appController

    property int activeTab: 0

    visible: true
    width: 1280
    height: 780
    minimumWidth: 960
    minimumHeight: 620
    title: "StudioFlow — Post-Production Pipeline"
    color: Theme.windowBg

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // Left navigation rail
        Rectangle {
            Layout.preferredWidth: 230
            Layout.fillHeight: true
            color: Theme.sidebarBg

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Theme.spaceMd
                spacing: Theme.spaceXs

                // Brand header
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.spaceSm
                    Layout.bottomMargin: Theme.spaceLg
                    Layout.leftMargin: Theme.spaceSm
                    spacing: 2

                    Text {
                        text: "STUDIOFLOW"
                        color: Theme.textPrimary
                        font.pixelSize: Theme.fontLg
                        font.weight: Font.Bold
                        font.letterSpacing: 1.4
                    }

                    Text {
                        text: "Post-Production Studio"
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontXs
                    }
                }

                SidebarButton {
                    Layout.fillWidth: true
                    text: "Projects"
                    active: root.activeTab === 0
                    badgeText: String(root.appController.totalProjects)
                    onClicked: root.activeTab = 0
                }

                SidebarButton {
                    Layout.fillWidth: true
                    text: "Media Assets"
                    active: root.activeTab === 1
                    badgeText: String(root.appController.totalAssets)
                    onClicked: root.activeTab = 1
                }

                SidebarButton {
                    Layout.fillWidth: true
                    text: "Pipeline Jobs"
                    active: root.activeTab === 2
                    badgeText: String(root.appController.totalJobs)
                    onClicked: root.activeTab = 2
                }

                Item {
                    Layout.fillHeight: true
                }

                SidebarButton {
                    Layout.fillWidth: true
                    text: "Settings"
                    active: root.activeTab === 3
                    onClicked: root.activeTab = 3
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.spaceSm
                    height: 1
                    color: Theme.borderSubtle
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.margins: Theme.spaceSm
                    spacing: Theme.spaceSm

                    Rectangle {
                        width: 8
                        height: 8
                        radius: 4
                        color: root.appController.backendConnected ? Theme.success : Theme.danger
                    }

                    Text {
                        text: root.appController.backendStatusText
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontXs
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                }
            }

            Rectangle {
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: 1
                color: Theme.borderSubtle
            }
        }

        // Main workspace area
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Top utility bar
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 52
                color: Theme.sidebarBg

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spaceXl
                    anchors.rightMargin: Theme.spaceXl
                    spacing: Theme.spaceMd

                    Text {
                        text: root.appController.backendUrl
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontSm
                        elide: Text.ElideMiddle
                        Layout.fillWidth: true
                    }

                    BusyIndicator {
                        running: root.appController.busy
                        visible: root.appController.busy
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 20
                    }

                    Button {
                        text: "Refresh"
                        onClicked: root.appController.refreshAll()
                        background: Rectangle {
                            radius: Theme.radiusSm
                            color: parent.hovered ? Theme.surfaceRaised : Theme.surfaceBg
                            border.width: 1
                            border.color: Theme.borderSubtle
                        }
                        contentItem: Text {
                            text: parent.text
                            color: Theme.textPrimary
                            font.pixelSize: Theme.fontSm
                            leftPadding: 12
                            rightPadding: 12
                            topPadding: 6
                            bottomPadding: 6
                        }
                    }
                }

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: Theme.borderSubtle
                }
            }

            // Dismissible error banner
            Rectangle {
                Layout.fillWidth: true
                visible: root.appController.lastError.length > 0
                implicitHeight: visible ? 40 : 0
                color: "#2E171B"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.spaceXl
                    anchors.rightMargin: Theme.spaceMd
                    spacing: Theme.spaceMd

                    Text {
                        text: root.appController.lastError
                        color: "#FCA5A5"
                        font.pixelSize: Theme.fontSm
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }

                    Button {
                        text: "Dismiss"
                        onClicked: root.appController.clearError()
                        background: Rectangle {
                            color: "transparent"
                        }
                        contentItem: Text {
                            text: parent.text
                            color: "#FCA5A5"
                            font.pixelSize: Theme.fontXs
                        }
                    }
                }
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: root.activeTab

                ProjectsView {
                    controller: root.appController
                }

                AssetsView {
                    controller: root.appController
                }

                PipelineView {
                    controller: root.appController
                }

                SettingsView {
                    controller: root.appController
                }
            }
        }
    }
}
