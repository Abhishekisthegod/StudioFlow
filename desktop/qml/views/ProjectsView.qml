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
            title: "Projects"
            subtitle: "Active productions, frame-rate defaults, and delivery targets."

            Button {
                text: "New Project"
                onClicked: newProjectDialog.open()
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: parent.hovered ? Theme.accentHover : Theme.accent
                }
                contentItem: Text {
                    text: parent.text
                    color: "#FFFFFF"
                    font.pixelSize: Theme.fontSm
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    leftPadding: 14
                    rightPadding: 14
                    topPadding: 8
                    bottomPadding: 8
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spaceMd

            StatCard {
                Layout.fillWidth: true
                label: "Total Projects"
                value: String(root.controller.totalProjects)
                accentColor: Theme.accent
            }
            StatCard {
                Layout.fillWidth: true
                label: "Media Assets"
                value: String(root.controller.totalAssets)
                accentColor: Theme.info
            }
            StatCard {
                Layout.fillWidth: true
                label: "Pipeline Jobs"
                value: String(root.controller.totalJobs)
                accentColor: Theme.warning
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: Theme.radiusMd
            color: Theme.surfaceBg
            border.width: 1
            border.color: Theme.borderSubtle
            clip: true

            ListView {
                id: projectsList
                anchors.fill: parent
                anchors.margins: Theme.spaceSm
                spacing: Theme.spaceSm
                model: root.controller.projects
                ScrollBar.vertical: ScrollBar {}

                delegate: Rectangle {
                    required property var modelData
                    width: projectsList.width
                    height: 68
                    radius: Theme.radiusSm
                    color: Theme.surfaceRaised
                    border.width: 1
                    border.color: Theme.borderSubtle

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.spaceLg
                        anchors.rightMargin: Theme.spaceLg
                        spacing: Theme.spaceMd

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Text {
                                text: modelData.name || "Untitled Project"
                                color: Theme.textPrimary
                                font.pixelSize: Theme.fontMd
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }

                            Text {
                                text: (modelData.client_name ? modelData.client_name + "  •  " : "")
                                    + (modelData.resolution || "3840x2160")
                                    + " @ "
                                    + (modelData.frame_rate || 24)
                                    + " fps"
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSm
                            }
                        }

                        StatusBadge {
                            status: modelData.status || "active"
                        }
                    }
                }

                Label {
                    anchors.centerIn: parent
                    visible: projectsList.count === 0
                    text: root.controller.backendConnected
                        ? "No projects yet. Create your first production project to get started."
                        : "Connect to the StudioFlow FastAPI backend to load projects."
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontMd
                }
            }
        }
    }

    Dialog {
        id: newProjectDialog
        title: "Create Studio Project"
        modal: true
        anchors.centerIn: parent
        width: 420
        padding: Theme.spaceXl

        background: Rectangle {
            radius: Theme.radiusMd
            color: Theme.surfaceBg
            border.width: 1
            border.color: Theme.borderSubtle
        }

        header: Item {
            implicitHeight: 48
            Text {
                anchors.left: parent.left
                anchors.leftMargin: Theme.spaceXl
                anchors.verticalCenter: parent.verticalCenter
                text: newProjectDialog.title
                color: Theme.textPrimary
                font.pixelSize: Theme.fontLg
                font.weight: Font.DemiBold
            }
            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: Theme.borderSubtle
            }
        }

        footer: Item {
            implicitHeight: 56
            Rectangle {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: Theme.borderSubtle
            }
            RowLayout {
                anchors.right: parent.right
                anchors.rightMargin: Theme.spaceXl
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spaceSm

                Button {
                    text: "Cancel"
                    onClicked: newProjectDialog.reject()
                    background: Rectangle {
                        radius: Theme.radiusSm
                        color: parent.hovered ? Theme.surfaceRaised : "transparent"
                        border.width: 1
                        border.color: Theme.borderSubtle
                    }
                    contentItem: Text {
                        text: parent.text
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSm
                        leftPadding: 14
                        rightPadding: 14
                        topPadding: 7
                        bottomPadding: 7
                    }
                }

                Button {
                    text: "Create"
                    onClicked: newProjectDialog.accept()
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
                        topPadding: 7
                        bottomPadding: 7
                    }
                }
            }
        }

        ColumnLayout {
            width: parent.width
            spacing: Theme.spaceMd

            TextField {
                id: nameField
                Layout.fillWidth: true
                placeholderText: "Project name (e.g., Horizon Launch Film)"
                color: Theme.textPrimary
                placeholderTextColor: Theme.textMuted
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: Theme.surfaceRaised
                    border.width: 1
                    border.color: Theme.borderSubtle
                }
            }

            TextField {
                id: clientField
                Layout.fillWidth: true
                placeholderText: "Client (optional)"
                color: Theme.textPrimary
                placeholderTextColor: Theme.textMuted
                background: Rectangle {
                    radius: Theme.radiusSm
                    color: Theme.surfaceRaised
                    border.width: 1
                    border.color: Theme.borderSubtle
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceSm

                TextField {
                    id: resolutionField
                    Layout.fillWidth: true
                    text: "3840x2160"
                    placeholderText: "Resolution"
                    color: Theme.textPrimary
                    placeholderTextColor: Theme.textMuted
                    background: Rectangle {
                        radius: Theme.radiusSm
                        color: Theme.surfaceRaised
                        border.width: 1
                        border.color: Theme.borderSubtle
                    }
                }

                TextField {
                    id: fpsField
                    Layout.preferredWidth: 110
                    text: "24"
                    placeholderText: "FPS"
                    color: Theme.textPrimary
                    placeholderTextColor: Theme.textMuted
                    background: Rectangle {
                        radius: Theme.radiusSm
                        color: Theme.surfaceRaised
                        border.width: 1
                        border.color: Theme.borderSubtle
                    }
                }
            }
        }

        onAccepted: {
            const fps = parseFloat(fpsField.text)
            root.controller.createProject(
                nameField.text,
                clientField.text,
                resolutionField.text,
                isNaN(fps) ? 24.0 : fps
            )
            nameField.text = ""
            clientField.text = ""
        }
    }
}
