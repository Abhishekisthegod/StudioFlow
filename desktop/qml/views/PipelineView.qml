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
            title: "Pipeline Jobs"
            subtitle: "Transcoding, proxy generation, rendering, and AI processing queue."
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
                id: jobsList
                anchors.fill: parent
                anchors.margins: Theme.spaceSm
                spacing: Theme.spaceSm
                model: root.controller.jobs
                ScrollBar.vertical: ScrollBar {}

                delegate: Rectangle {
                    required property var modelData
                    width: jobsList.width
                    height: 74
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
                            spacing: 4

                            Text {
                                text: (modelData.job_type || "job").replace(/_/g, " ").toUpperCase()
                                color: Theme.textPrimary
                                font.pixelSize: Theme.fontMd
                                font.weight: Font.DemiBold
                            }

                            Text {
                                text: "Priority " + (modelData.priority !== undefined ? modelData.priority : 5)
                                    + "  •  Progress " + Math.round(modelData.progress_pct || 0) + "%"
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSm
                            }
                        }

                        StatusBadge {
                            status: modelData.status || "queued"
                        }

                        Button {
                            visible: modelData.status === "queued" || modelData.status === "running"
                            text: "Cancel"
                            onClicked: root.controller.cancelJob(modelData.id)
                            background: Rectangle {
                                radius: Theme.radiusSm
                                color: parent.hovered ? "#3A2226" : "transparent"
                                border.width: 1
                                border.color: Theme.danger
                            }
                            contentItem: Text {
                                text: parent.text
                                color: Theme.danger
                                font.pixelSize: Theme.fontSm
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                leftPadding: 10
                                rightPadding: 10
                                topPadding: 5
                                bottomPadding: 5
                            }
                        }
                    }
                }

                Label {
                    anchors.centerIn: parent
                    visible: jobsList.count === 0
                    text: "No pipeline jobs queued. Submit jobs via POST /api/v1/jobs."
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontMd
                }
            }
        }
    }
}
