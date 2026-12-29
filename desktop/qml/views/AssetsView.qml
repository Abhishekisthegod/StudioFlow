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
            title: "Media Assets"
            subtitle: "Registered video, audio, subtitle, proxy, and render output references."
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
                id: assetsList
                anchors.fill: parent
                anchors.margins: Theme.spaceSm
                spacing: Theme.spaceSm
                model: root.controller.assets
                ScrollBar.vertical: ScrollBar {}

                delegate: Rectangle {
                    required property var modelData
                    width: assetsList.width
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
                                text: modelData.filename || "Unnamed asset"
                                color: Theme.textPrimary
                                font.pixelSize: Theme.fontMd
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }

                            Text {
                                text: (modelData.asset_kind || "video").toUpperCase()
                                    + (modelData.codec ? "  •  " + modelData.codec : "")
                                    + (modelData.resolution ? "  •  " + modelData.resolution : "")
                                    + (modelData.storage_uri ? "  •  " + modelData.storage_uri : "")
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSm
                                elide: Text.ElideMiddle
                                Layout.fillWidth: true
                            }
                        }

                        StatusBadge {
                            status: modelData.ingest_status || "pending"
                        }
                    }
                }

                Label {
                    anchors.centerIn: parent
                    visible: assetsList.count === 0
                    text: "No media assets registered yet. Register assets via POST /api/v1/assets."
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontMd
                }
            }
        }
    }
}
