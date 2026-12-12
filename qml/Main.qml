import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia
import DeepFaceLive.Remote

ApplicationWindow {
    id: root
    width: 1360
    height: 820
    minimumWidth: 1020
    minimumHeight: 640
    visible: true
    title: qsTr("DeepFaceLive Remote - LAN H.264 Streamer")

    palette.window: "#12151c"
    palette.windowText: "#eaeef7"
    palette.base: "#1a1f29"
    palette.alternateBase: "#202634"
    palette.text: "#eaeef7"
    palette.button: "#252c3b"
    palette.buttonText: "#eaeef7"
    palette.highlight: "#3b82f6"
    palette.highlightedText: "#ffffff"
    palette.accent: "#3b82f6"

    function returnViewLabel(modeKey) {
        // Reference currentLanguage so bindings re-evaluate immediately alongside retranslate()
        var _lang = AppController.currentLanguage
        if (modeKey === "split_compare")
            return qsTr("Source + Swapped Split")
        if (modeKey === "source_only")
            return qsTr("Source Only")
        return qsTr("Swapped Face (Auto)")
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 12

        // ==================== Top Connection, mDNS & Language Bar ====================
        Frame {
            Layout.fillWidth: true
            padding: 10
            background: Rectangle {
                color: "#191e28"
                border.color: "#2b3344"
                radius: 8
            }

            RowLayout {
                anchors.fill: parent
                spacing: 10

                Label {
                    text: qsTr("LAN Server (mDNS):")
                    font.weight: Font.DemiBold
                    color: "#9fb0cc"
                }

                ComboBox {
                    id: mdnsCombo
                    Layout.preferredWidth: 250
                    model: AppController.discoveredServers
                    textRole: "display"
                    displayText: AppController.discoveredServers.length > 0
                                 ? currentText
                                 : (AppController.scanning ? qsTr("Scanning LAN...") : qsTr("No mDNS server found (use IP)"))
                    onActivated: function(idx) {
                        AppController.selectDiscoveredServer(idx)
                    }
                }

                Button {
                    text: AppController.scanning ? qsTr("Scanning...") : qsTr("Scan LAN")
                    enabled: !AppController.scanning
                    onClicked: AppController.scanLanServers()
                }

                Rectangle { width: 1; height: 24; color: "#2d3548" }

                Label { text: qsTr("Host:"); color: "#9fb0cc" }
                TextField {
                    id: hostField
                    Layout.preferredWidth: 138
                    text: AppController.serverHost
                    enabled: !AppController.connected && !AppController.connecting
                    selectByMouse: true
                    onEditingFinished: AppController.serverHost = text
                }

                Label { text: qsTr("Port:"); color: "#9fb0cc" }
                TextField {
                    id: portField
                    Layout.preferredWidth: 68
                    text: AppController.serverPort.toString()
                    enabled: !AppController.connected && !AppController.connecting
                    selectByMouse: true
                    validator: IntValidator { bottom: 1; top: 65535 }
                    onEditingFinished: AppController.serverPort = parseInt(text) || 9000
                }

                Button {
                    text: (AppController.connected || AppController.connecting)
                          ? qsTr("Disconnect")
                          : qsTr("Connect & Stream")
                    highlighted: !AppController.connected
                    onClicked: {
                        AppController.serverHost = hostField.text
                        AppController.serverPort = parseInt(portField.text) || 9000
                        AppController.toggleConnect()
                    }
                }

                Item { Layout.fillWidth: true }

                // Connection status pill
                Rectangle {
                    radius: 12
                    color: AppController.connected ? "#143828" : (AppController.connecting ? "#3b2f13" : "#232834")
                    border.color: AppController.connected ? "#22c55e" : (AppController.connecting ? "#f59e0b" : "#3b4356")
                    implicitHeight: 28
                    implicitWidth: statusRow.implicitWidth + 20

                    RowLayout {
                        id: statusRow
                        anchors.centerIn: parent
                        spacing: 7
                        Rectangle {
                            width: 8; height: 8; radius: 4
                            color: AppController.connected ? "#22c55e" : (AppController.connecting ? "#f59e0b" : "#64748b")
                        }
                        Label {
                            text: AppController.statusText
                            font.pixelSize: 12
                            color: "#e2e8f0"
                        }
                    }
                }

                Rectangle { width: 1; height: 24; color: "#2d3548" }

                Label {
                    text: qsTr("Language:")
                    color: "#9fb0cc"
                }

                ComboBox {
                    id: langCombo
                    Layout.preferredWidth: 112
                    model: AppController.availableLanguages
                    textRole: "label"
                    valueRole: "code"
                    Component.onCompleted: {
                        var idx = indexOfValue(AppController.currentLanguage)
                        if (idx >= 0)
                            currentIndex = idx
                    }
                    Connections {
                        target: AppController
                        function onLanguageChanged() {
                            var idx = langCombo.indexOfValue(AppController.currentLanguage)
                            if (idx >= 0 && langCombo.currentIndex !== idx)
                                langCombo.currentIndex = idx
                        }
                    }
                    onActivated: AppController.setLanguage(currentValue)
                }
            }
        }

        // ==================== Capture, Encoder & Return View Bar ====================
        Frame {
            Layout.fillWidth: true
            padding: 10
            background: Rectangle {
                color: "#191e28"
                border.color: "#2b3344"
                radius: 8
            }

            RowLayout {
                anchors.fill: parent
                spacing: 10

                Label { text: qsTr("Input Source:"); font.weight: Font.DemiBold; color: "#9fb0cc" }
                ComboBox {
                    id: sourceCombo
                    Layout.preferredWidth: 250
                    model: AppController.videoSources
                    currentIndex: AppController.currentSourceIndex
                    onModelChanged: {
                        if (AppController.currentSourceIndex >= 0 && AppController.currentSourceIndex < count)
                            currentIndex = AppController.currentSourceIndex
                    }
                    onActivated: applySettings()
                }

                Button {
                    text: qsTr("Refresh")
                    onClicked: AppController.refreshVideoSources()
                }

                Label { text: qsTr("Resolution:"); color: "#9fb0cc" }
                ComboBox {
                    id: resCombo
                    Layout.preferredWidth: 118
                    model: ["1280x720", "640x480", "1920x1080"]
                    currentIndex: 0
                    onActivated: applySettings()
                }

                Label { text: qsTr("FPS:"); color: "#9fb0cc" }
                ComboBox {
                    id: fpsCombo
                    Layout.preferredWidth: 76
                    model: ["30", "60", "15"]
                    currentIndex: 0
                    onActivated: applySettings()
                }

                Label { text: qsTr("Bitrate:"); color: "#9fb0cc" }
                ComboBox {
                    id: bitrateCombo
                    Layout.preferredWidth: 118
                    model: ["4000 kbps", "2000 kbps", "8000 kbps"]
                    currentIndex: 0
                    onActivated: applySettings()
                }

                Rectangle { width: 1; height: 24; color: "#2d3548" }

                Label { text: qsTr("Return View:"); font.weight: Font.DemiBold; color: "#9fb0cc" }
                ComboBox {
                    id: effectCombo
                    Layout.preferredWidth: 195
                    model: ["merged_or_source", "split_compare", "source_only"]
                    displayText: root.returnViewLabel(currentText)
                    delegate: ItemDelegate {
                        width: effectCombo.width
                        text: root.returnViewLabel(modelData)
                        highlighted: effectCombo.highlightedIndex === index
                    }
                    onActivated: AppController.selectEffectMode(currentText)
                }

                Item { Layout.fillWidth: true }

                Button {
                    text: qsTr("Force IDR")
                    enabled: AppController.connected
                    onClicked: AppController.requestKeyframe()
                }
            }
        }

        // ==================== Dual Video Preview Stage ====================
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12

            // Left: Local Capture Feed
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#0c0f14"
                border.color: "#2b3344"
                border.width: 1
                radius: 10
                clip: true

                VideoOutput {
                    id: localVideoOutput
                    anchors.fill: parent
                    anchors.margins: 2
                    fillMode: VideoOutput.PreserveAspectFit
                    Component.onCompleted: AppController.setLocalVideoSink(localVideoOutput.videoSink)
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: 12
                    radius: 6
                    color: "#cc141923"
                    border.color: "#3b82f6"
                    implicitWidth: localTag.implicitWidth + 16
                    implicitHeight: 26
                    Label {
                        id: localTag
                        anchors.centerIn: parent
                        text: qsTr("LOCAL CAPTURE (%1 @ %2fps)").arg(AppController.resolutionPreset).arg(AppController.targetFps)
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                        color: "#93c5fd"
                    }
                }
            }

            // Right: Remote Processed Return Feed
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#0c0f14"
                border.color: AppController.connected ? "#1e6f4c" : "#2b3344"
                border.width: AppController.connected ? 2 : 1
                radius: 10
                clip: true

                VideoOutput {
                    id: remoteVideoOutput
                    anchors.fill: parent
                    anchors.margins: 2
                    fillMode: VideoOutput.PreserveAspectFit
                    Component.onCompleted: AppController.setRemoteVideoSink(remoteVideoOutput.videoSink)
                }

                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: 8
                    visible: !AppController.connected || AppController.rxFrames === 0

                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: AppController.connected
                              ? qsTr("Waiting for downstream H.264 IDR frame...")
                              : qsTr("Not Connected to Remote Server")
                        font.pixelSize: 17
                        font.weight: Font.DemiBold
                        color: "#94a3b8"
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Enable 'Remote source (LAN)' in DeepFaceLive and click 'Connect & Stream'")
                        font.pixelSize: 13
                        color: "#64748b"
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: 12
                    radius: 6
                    color: "#cc141923"
                    border.color: "#22c55e"
                    implicitWidth: remoteTag.implicitWidth + 16
                    implicitHeight: 26
                    Label {
                        id: remoteTag
                        anchors.centerIn: parent
                        text: qsTr("REMOTE PROCESSED RETURN (UDP Raw H.264)")
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                        color: "#86efac"
                    }
                }
            }
        }

        // ==================== Bottom Telemetry Bar ====================
        Frame {
            Layout.fillWidth: true
            padding: 8
            background: Rectangle {
                color: "#161a23"
                border.color: "#262d3d"
                radius: 8
            }

            RowLayout {
                anchors.fill: parent
                spacing: 22

                Label {
                    text: qsTr("TX: %1 fps (%2 kbps)")
                          .arg(AppController.txFps.toFixed(1))
                          .arg(AppController.txBitrateKbps)
                    color: "#93c5fd"
                }

                Label {
                    text: qsTr("RX: %1 fps (%2 kbps)")
                          .arg(AppController.rxFps.toFixed(1))
                          .arg(AppController.rxBitrateKbps)
                    color: "#86efac"
                }

                Label {
                    text: qsTr("Ping RTT: %1 ms").arg(AppController.rttMs)
                    color: "#e2e8f0"
                }

                Label {
                    text: qsTr("Round-Trip Video Latency: %1 ms").arg(AppController.videoLatencyMs)
                    font.weight: Font.DemiBold
                    color: "#fcd34d"
                }

                Label {
                    text: qsTr("Frames TX/RX/Drop: %1 / %2 / %3")
                          .arg(AppController.txFrames)
                          .arg(AppController.rxFrames)
                          .arg(AppController.droppedFrames)
                    color: "#cbd5e1"
                }

                Item { Layout.fillWidth: true }

                Button {
                    id: updateBtn
                    implicitHeight: 26
                    leftPadding: 10
                    rightPadding: 10
                    text: AppController.updateAvailable
                          ? qsTr("New v%1").arg(AppController.latestVersion)
                          : (AppController.updateChecking ? qsTr("Checking...") : qsTr("Check Update"))
                    highlighted: AppController.updateAvailable
                    onClicked: {
                        if (AppController.updateAvailable)
                            AppController.openUpdateDialog()
                        else
                            AppController.checkForUpdates()
                    }
                }

                Label {
                    text: qsTr("Qt %1 | v%2").arg(AppController.qtVersion).arg(AppController.appVersion)
                    font.pixelSize: 12
                    color: "#64748b"
                }
            }
        }
    }

    // ==================== Auto-Update Modal Dialog ====================
    Dialog {
        id: updateDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 520
        modal: true
        padding: 18
        visible: AppController.updateDialogVisible
        closePolicy: AppController.updateDownloading
                     ? Popup.NoAutoClose
                     : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)
        onClosed: AppController.closeUpdateDialog()

        background: Rectangle {
            color: "#191e28"
            border.color: "#334155"
            border.width: 1
            radius: 10
        }

        header: Rectangle {
            color: "#131720"
            height: 46
            radius: 10
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 10
                color: "#131720"
            }
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: "#2b3344"
            }
            Label {
                anchors.left: parent.left
                anchors.leftMargin: 18
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Software Update")
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: "#eaeef7"
            }
        }

        contentItem: ColumnLayout {
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: 18

                Label {
                    text: qsTr("Current Version: v%1").arg(AppController.appVersion)
                    color: "#9fb0cc"
                }

                Label {
                    visible: AppController.updateAvailable
                    text: qsTr("Latest Version: v%1").arg(AppController.latestVersion)
                    font.weight: Font.DemiBold
                    color: "#86efac"
                }
            }

            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: AppController.updateStatusText.length > 0
                text: AppController.updateStatusText
                color: "#e2e8f0"
            }

            Label {
                Layout.fillWidth: true
                visible: AppController.updateAvailable && AppController.updateAssetName.length > 0
                text: qsTr("Package: %1 (%2 MB)")
                      .arg(AppController.updateAssetName)
                      .arg(AppController.updateSizeMb.toFixed(1))
                font.pixelSize: 12
                color: "#94a3b8"
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                visible: AppController.updateAvailable && AppController.updateReleaseNotes.length > 0

                Label {
                    text: qsTr("Release Notes:")
                    font.weight: Font.DemiBold
                    color: "#9fb0cc"
                }

                ScrollView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 160
                    clip: true
                    background: Rectangle {
                        color: "#11151d"
                        border.color: "#2b3344"
                        radius: 6
                    }

                    TextArea {
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.Wrap
                        text: AppController.updateReleaseNotes
                        color: "#cbd5e1"
                        background: null
                    }
                }
            }

            ProgressBar {
                Layout.fillWidth: true
                visible: AppController.updateBusy
                indeterminate: AppController.updateChecking
                from: 0.0
                to: 1.0
                value: AppController.updateProgress
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 4
                spacing: 10

                Button {
                    visible: AppController.updateAvailable && !AppController.updateBusy && !AppController.updateForce
                    text: qsTr("Skip This Version")
                    onClicked: AppController.skipUpdateVersion()
                }

                Item { Layout.fillWidth: true }

                Button {
                    visible: !AppController.updateAvailable && !AppController.updateBusy
                    text: qsTr("Check Again")
                    onClicked: AppController.checkForUpdates()
                }

                Button {
                    visible: AppController.updateDownloading
                    text: qsTr("Cancel Download")
                    onClicked: AppController.cancelUpdateDownload()
                }

                Button {
                    visible: !AppController.updateDownloading
                    enabled: !AppController.updateBusy || AppController.updateChecking
                    text: AppController.updateAvailable ? qsTr("Later") : qsTr("Close")
                    onClicked: AppController.closeUpdateDialog()
                }

                Button {
                    visible: AppController.updateAvailable && !AppController.updateDownloading
                    enabled: !AppController.updateBusy
                    highlighted: true
                    text: qsTr("Update Now")
                    onClicked: AppController.startUpdate()
                }
            }
        }
    }

    function applySettings() {
        var br = parseInt(bitrateCombo.currentText) || 4000
        var fps = parseInt(fpsCombo.currentText) || 30
        AppController.applyCaptureSettings(sourceCombo.currentIndex, resCombo.currentText, fps, br)
    }
}
