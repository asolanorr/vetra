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
    title: "Vetra"
    color: theme.background
    Component.onCompleted: backend.setRenderWindow(win)

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool full: visibility === Window.FullScreen
    property int previousVisibility: Window.Windowed
    property bool helpVisible: false
    property bool closeAfterRecording: false
    readonly property bool recordingBusy: backend.recorder.recording || backend.recorder.finalizing
    readonly property string recordingStatus: {
        void translator.language
        return backend.recorder.status
    }

    onClosing: function(event) {
        if (recordingBusy) {
            event.accepted = false
            closeAfterRecording = true
            if (backend.recorder.recording)
                backend.toggleRecording()
        }
    }

    Connections {
        target: backend.recorder
        function onChanged() {
            if (win.closeAfterRecording && !win.recordingBusy)
                Qt.callLater(win.close)
        }
    }
    readonly property string streamStatus: {
        void translator.language
        return backend.status
    }
    readonly property string audioStatus: {
        void translator.language
        return backend.audioStatus
    }

    component SharpnessOption: MenuItem {
        required property int strength
        checkable: true
        checked: backend.sharpness === strength
        onTriggered: {
            backend.sharpness = strength
            backend.enhanced = true
        }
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
    Shortcut { sequence: "I"; onActivated: backend.showMetrics = !backend.showMetrics }
    Shortcut { sequence: "G"; onActivated: backend.smooth = !backend.smooth }
    Shortcut { sequence: "S"; onActivated: backend.enhanced = !backend.enhanced }
    Shortcut { sequence: "M"; onActivated: backend.muted = !backend.muted }
    Shortcut { sequence: "?"; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut {
        sequence: "R"
        enabled: backend.live && !backend.recorder.finalizing
        onActivated: backend.toggleRecording()
    }
    Shortcut { sequence: "Q"; onActivated: win.close() }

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
                    text: "Vetra"
                    visible: win.width >= 610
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
                Button {
                    text: backend.recorder.recording ? qsTr("Stop recording") : qsTr("Record")
                    enabled: backend.live && !backend.recorder.finalizing
                    onClicked: backend.toggleRecording()
                }
                ToolButton {
                    id: videoSettings
                    text: qsTr("Video")
                    onClicked: videoMenu.open()

                    Menu {
                        id: videoMenu
                        y: videoSettings.height
                        MenuItem {
                            text: qsTr("120 FPS interpolation")
                            checkable: true
                            checked: backend.smooth
                            onTriggered: backend.smooth = checked
                        }
                        MenuItem {
                            text: qsTr("Enhance detail")
                            checkable: true
                            checked: backend.enhanced
                            onTriggered: backend.enhanced = checked
                        }
                        Menu {
                            title: qsTr("Sharpness strength")
                            SharpnessOption { text: qsTr("Low"); strength: 30 }
                            SharpnessOption { text: qsTr("Medium"); strength: 70 }
                            SharpnessOption { text: qsTr("High"); strength: 100 }
                        }
                        MenuItem {
                            text: qsTr("Fullscreen metrics")
                            checkable: true
                            checked: backend.showMetrics
                            onTriggered: backend.showMetrics = checked
                        }
                    }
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
                id: videoArea
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#08090b"

                readonly property bool shaderSupported: GraphicsInfo.api !== GraphicsInfo.Software
                    && GraphicsInfo.api !== GraphicsInfo.Unknown
                readonly property bool gpuDetail: shaderSupported && backend.enhanced && backend.live
                readonly property real sourceWidth: preview.sourceRect.width || 1920
                readonly property real sourceHeight: preview.sourceRect.height || 1080
                readonly property real fit: Math.min(width / sourceWidth, height / sourceHeight)

                onShaderSupportedChanged: backend.setGpuDetailSupported(shaderSupported)

                VideoOutput {
                    id: preview
                    anchors.centerIn: parent
                    width: videoArea.gpuDetail ? videoArea.sourceWidth : parent.width
                    height: videoArea.gpuDetail ? videoArea.sourceHeight : parent.height
                    fillMode: videoArea.gpuDetail ? VideoOutput.Stretch : VideoOutput.PreserveAspectFit
                    Component.onCompleted: {
                        backend.setVideoSink(videoSink)
                        backend.setGpuDetailSupported(videoArea.shaderSupported)
                    }
                }

                ShaderEffect {
                    anchors.centerIn: parent
                    visible: videoArea.gpuDetail
                    width: videoArea.sourceWidth * videoArea.fit
                    height: videoArea.sourceHeight * videoArea.fit
                    property size sourceSize: Qt.size(videoArea.sourceWidth, videoArea.sourceHeight)
                    property real sharpness: backend.sharpness / 100.0
                    property real upscale: videoArea.fit * win.screen.devicePixelRatio > 1.01 ? 1.0 : 0.0
                    property var source: ShaderEffectSource {
                        sourceItem: videoArea.gpuDetail ? preview : null
                        textureSize: Qt.size(videoArea.sourceWidth, videoArea.sourceHeight)
                        hideSource: videoArea.gpuDetail
                        smooth: true
                        visible: false
                    }
                    fragmentShader: "qrc:/src/shaders/detail.frag.qsb"
                }

                Rectangle {
                    id: metricsHud
                    objectName: "metricsHud"
                    visible: win.full && backend.showMetrics && !win.helpVisible
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: 18
                    width: metricsColumn.implicitWidth + 28
                    height: metricsColumn.implicitHeight + 20
                    radius: theme.radius
                    color: "#df12141a"
                    border.color: "#50ffffff"

                    function number(value, digits) {
                        return value === undefined ? "—" : Number(value).toLocaleString(Qt.locale(), "f", digits)
                    }

                    Column {
                        id: metricsColumn
                        anchors.centerIn: parent
                        spacing: 4

                        Label {
                            color: "#f2f3f5"
                            text: qsTr("Capture  %1 FPS").arg(metricsHud.number(backend.metrics.capture, 0))
                        }
                        Label {
                            color: "#f2f3f5"
                            text: qsTr("Rendered video  %1 FPS").arg(metricsHud.number(backend.metrics.render, 0))
                        }
                        Label {
                            color: "#f2f3f5"
                            text: qsTr("Capture to render  %1 ms").arg(metricsHud.number(backend.metrics.latency, 1))
                        }
                    }
                }

                Rectangle {
                    visible: win.full && (win.recordingBusy || backend.recorder.hasError)
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.margins: 18
                    width: recordLabel.implicitWidth + 24
                    height: recordLabel.implicitHeight + 16
                    radius: theme.radius
                    color: "#df12141a"
                    border.color: backend.recorder.recording ? "#ff6b71" : "#50ffffff"
                    Label {
                        id: recordLabel
                        anchors.centerIn: parent
                        color: "#f2f3f5"
                        text: win.recordingStatus
                    }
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
                        Label { text: qsTr("G   Toggle 120 FPS interpolation") }
                        Label { text: qsTr("S   Toggle detail enhancement") }
                        Label { text: qsTr("I   Toggle fullscreen metrics") }
                        Label { text: qsTr("R   Start or stop recording") }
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
                    text: win.recordingStatus || win.audioStatus || win.streamStatus
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
                Label {
                    visible: backend.live && backend.outputFps > 0
                    text: qsTr("%1 FPS submitted").arg(backend.outputFps)
                }
            }
        }
    }
}
