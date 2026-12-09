import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtMultimedia

ApplicationWindow {
    id: win
    width: 1120
    height: 720
    minimumWidth: 530
    minimumHeight: 340
    visible: true
    title: "Neo View"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool full: visibility === Window.FullScreen
    property int previousVisibility: Window.Windowed
    property bool helpVisible: false
    readonly property string streamStatus: {
        void translator.language
        return backend.status
    }
    readonly property string audioStatus: {
        void translator.language
        return backend.audioStatus
    }

    function toggleFullscreen() {
        if (full) {
            if (previousVisibility === Window.Maximized)
                showMaximized()
            else
                showNormal()
        } else {
            previousVisibility = visibility
            showFullScreen()
        }
    }

    function toggleCapture() {
        if (backend.active)
            backend.stop()
        else
            backend.start()
    }

    Shortcut { sequence: "F"; onActivated: win.toggleFullscreen() }
    Shortcut { sequence: "F11"; onActivated: win.toggleFullscreen() }
    Shortcut {
        sequence: "Escape"
        enabled: win.full || win.helpVisible
        onActivated: {
            if (win.helpVisible)
                win.helpVisible = false
            else
                win.toggleFullscreen()
        }
    }
    Shortcut { sequence: "Space"; onActivated: win.toggleCapture() }
    Shortcut { sequence: "M"; onActivated: backend.muted = !backend.muted }
    Shortcut { sequence: "?"; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Q"; onActivated: Qt.quit() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            RowLayout {
                visible: !win.full
                Layout.fillWidth: true
                Layout.leftMargin: 18
                Layout.rightMargin: 12
                Layout.topMargin: 8
                Layout.bottomMargin: 8
                spacing: 10

                Label {
                    text: "Neo View"
                    color: theme.foreground
                    font.pixelSize: 20
                    font.weight: Font.DemiBold
                }
                Item { Layout.fillWidth: true }
                ToolButton {
                    text: backend.active ? qsTr("Stop") : qsTr("Start")
                    onClicked: win.toggleCapture()
                }
                ToolButton {
                    text: backend.muted ? qsTr("Unmute") : qsTr("Mute")
                    enabled: backend.audioAvailable
                    onClicked: backend.muted = !backend.muted
                }
                ToolButton {
                    text: qsTr("Fullscreen")
                    onClicked: win.toggleFullscreen()
                }
                ToolButton {
                    text: "?"
                    Accessible.name: qsTr("Shortcuts")
                    onClicked: win.helpVisible = !win.helpVisible
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#08090b"

                VideoOutput {
                    id: preview
                    anchors.fill: parent
                    fillMode: VideoOutput.PreserveAspectFit
                    Component.onCompleted: backend.setVideoSink(videoSink)
                }

                HoverHandler {
                    enabled: win.full && !win.helpVisible
                    cursorShape: Qt.BlankCursor
                }
                TapHandler {
                    onDoubleTapped: win.toggleFullscreen()
                }

                Label {
                    visible: !backend.live && !win.helpVisible
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 48, 640)
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: win.streamStatus
                    color: "#f2f3f5"
                    font.pixelSize: 17
                }

                Rectangle {
                    visible: win.helpVisible
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 36, 420)
                    height: shortcuts.implicitHeight + 44
                    color: theme.background
                    border.color: theme.accent
                    radius: theme.radius

                    ColumnLayout {
                        id: shortcuts
                        anchors.fill: parent
                        anchors.margins: 22
                        spacing: 10
                        Label {
                            text: qsTr("Shortcuts")
                            font.pixelSize: 20
                            font.weight: Font.DemiBold
                        }
                        Label { text: qsTr("F / F11   Fullscreen") }
                        Label { text: qsTr("Esc   Close shortcuts or leave fullscreen") }
                        Label { text: qsTr("Space   Start or stop capture") }
                        Label { text: qsTr("M   Mute or unmute") }
                        Label { text: qsTr("Q   Quit") }
                    }
                }
            }

            RowLayout {
                visible: !win.full
                Layout.fillWidth: true
                Layout.margins: 12
                spacing: 8
                Rectangle {
                    implicitWidth: 7
                    implicitHeight: 7
                    radius: implicitWidth / 2
                    color: backend.live ? theme.accent : theme.foreground
                }
                Label {
                    text: win.audioStatus || win.streamStatus
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
            }
        }
    }
}
