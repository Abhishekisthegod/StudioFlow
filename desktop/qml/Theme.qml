pragma Singleton

import QtQuick

QtObject {
    // Dark post-production studio palette
    readonly property color windowBg: "#0F1115"
    readonly property color sidebarBg: "#151820"
    readonly property color surfaceBg: "#1B1F2A"
    readonly property color surfaceRaised: "#232836"
    readonly property color borderSubtle: "#2C3344"

    readonly property color textPrimary: "#EDF0F7"
    readonly property color textSecondary: "#9AA4B8"
    readonly property color textMuted: "#6A7387"

    readonly property color accent: "#3B82F6"
    readonly property color accentHover: "#4F8FF7"
    readonly property color success: "#22C55E"
    readonly property color warning: "#F59E0B"
    readonly property color danger: "#EF4444"
    readonly property color info: "#06B6D4"

    // Spacing & shape tokens
    readonly property int spaceXs: 4
    readonly property int spaceSm: 8
    readonly property int spaceMd: 12
    readonly property int spaceLg: 16
    readonly property int spaceXl: 24
    readonly property int radiusSm: 6
    readonly property int radiusMd: 10

    // Typography
    readonly property int fontXs: 11
    readonly property int fontSm: 12
    readonly property int fontMd: 14
    readonly property int fontLg: 18
    readonly property int fontXl: 24
}
