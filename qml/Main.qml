import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia
import DeepFaceLive.Remote

ApplicationWindow {
    id: root
    width: 1240
    height: 740
    minimumWidth: 900
    minimumHeight: 560
    visible: true
    title: qsTr("DeepFaceLive Remote - LAN H.264 Streamer")
    color: "#eef2f6"

    // False = Dual Side-by-Side Monitors, True = Focus Remote Return + PiP Local Preview
    property bool focusRemoteLayout: false

    // ==================== Crisp Light Studio Palette ====================
    palette.window: "#eef2f6"
    palette.windowText: "#0f172a"
    palette.base: "#ffffff"
    palette.alternateBase: "#f8fafc"
    palette.text: "#0f172a"
    palette.brightText: "#ffffff"
    palette.button: "#ffffff"
    palette.buttonText: "#1e293b"
    palette.light: "#ffffff"
    palette.midlight: "#e2e8f0"
    palette.mid: "#cbd5e1"
    palette.dark: "#94a3b8"
    palette.shadow: "#64748b"
    palette.highlight: "#2563eb"
    palette.highlightedText: "#ffffff"
    palette.accent: "#2563eb"
    palette.placeholderText: "#94a3b8"

    function returnViewLabel(modeKey) {
        var _lang = AppController.currentLanguage
        if (modeKey === "merged_or_source")
            return qsTr("Swapped (Fallback Source)")
        if (modeKey === "split_compare")
            return qsTr("Source + Swapped Split")
        if (modeKey === "source_only")
            return qsTr("Source Only")
        return qsTr("Swapped")
    }

    function applySettings() {
        var br = parseInt(bitrateCombo.currentText) || 4000
        var fps = parseInt(fpsCombo.currentText) || 30
        AppController.applyCaptureSettings(sourceCombo.currentIndex, resCombo.currentText, fps, br)
    }

    // Reusable compact section header inside inspector cards
    component SectionHeader: RowLayout {
        id: secHdr
        property string titleText: ""
        property color accentColor: "#2563eb"
        Layout.fillWidth: true
        spacing: 6

        Rectangle {
            width: 3
            height: 13
            radius: 1.5
            color: secHdr.accentColor
        }
        Label {
            text: secHdr.titleText
            font.pixelSize: 12
            font.weight: Font.Bold
            color: "#1e293b"
        }
        Item { Layout.fillWidth: true }
    }

    // Reusable compact telemetry metric tile
    component MetricTile: Rectangle {
        id: metricRoot
        property string labelText: ""
        property string valueText: ""
        property color valueColor: "#0f172a"
        Layout.fillWidth: true
        implicitHeight: 44
        radius: 5
        color: "#f8fafc"
        border.color: "#e2e8f0"
        border.width: 1

        ColumnLayout {
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            anchors.topMargin: 4
            anchors.bottomMargin: 4
            spacing: 1

            Label {
                text: metricRoot.labelText
                font.pixelSize: 10
                color: "#64748b"
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            Label {
                text: metricRoot.valueText
                font.pixelSize: 12
                font.weight: Font.DemiBold
                color: metricRoot.valueColor
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ==================== 1. Slim Top Workbench Header Bar ====================
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 40
            color: "#ffffff"

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: "#cbd5e1"
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 8

                // Brand badge
                Rectangle {
                    width: 8
                    height: 18
                    radius: 2
                    color: "#2563eb"
                }

                Label {
                    text: qsTr("DeepFaceLive Remote")
                    font.pixelSize: 13
                    font.weight: Font.Bold
                    color: "#0f172a"
                }

                // Connection status pill
                Rectangle {
                    radius: 11
                    color: AppController.connected
                           ? "#ecfdf5"
                           : (AppController.connecting ? "#fffbeb" : "#f1f5f9")
                    border.color: AppController.connected
                                  ? "#86efac"
                                  : (AppController.connecting ? "#fcd34d" : "#cbd5e1")
                    implicitHeight: 22
                    implicitWidth: Math.min(statusRow.implicitWidth + 16, 310)

                    RowLayout {
                        id: statusRow
                        anchors.centerIn: parent
                        spacing: 5
                        Rectangle {
                            width: 7
                            height: 7
                            radius: 3.5
                            color: AppController.connected
                                   ? "#16a34a"
                                   : (AppController.connecting ? "#d97706" : "#94a3b8")
                        }
                        Label {
                            text: AppController.statusText
                            font.pixelSize: 11
                            font.weight: Font.Medium
                            color: AppController.connected
                                   ? "#166534"
                                   : (AppController.connecting ? "#92400e" : "#475569")
                            elide: Text.ElideRight
                            Layout.maximumWidth: 275
                        }
                    }
                }

                Item { Layout.fillWidth: true }

                // Stage Layout Switcher (Dual vs Focus PiP)
                Label {
                    text: qsTr("Layout:")
                    font.pixelSize: 11
                    color: "#64748b"
                }

                RowLayout {
                    spacing: 4
                    Button {
                        implicitHeight: 26
                        leftPadding: 9
                        rightPadding: 9
                        font.pixelSize: 11
                        text: qsTr("Dual Monitor")
                        highlighted: !root.focusRemoteLayout
                        onClicked: root.focusRemoteLayout = false
                    }
                    Button {
                        implicitHeight: 26
                        leftPadding: 9
                        rightPadding: 9
                        font.pixelSize: 11
                        text: qsTr("Focus + PiP")
                        highlighted: root.focusRemoteLayout
                        onClicked: root.focusRemoteLayout = true
                    }
                }

                Rectangle { width: 1; height: 18; color: "#e2e8f0" }

                Button {
                    id: updateBtn
                    implicitHeight: 26
                    leftPadding: 9
                    rightPadding: 9
                    font.pixelSize: 11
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

                Rectangle { width: 1; height: 18; color: "#e2e8f0" }

                Label {
                    text: qsTr("Language:")
                    font.pixelSize: 11
                    color: "#64748b"
                }

                ComboBox {
                    id: langCombo
                    Layout.preferredWidth: 98
                    implicitHeight: 26
                    font.pixelSize: 11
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

        // ==================== 2. Main Compact Workbench Body ====================
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 6
            spacing: 6

            // ---------- Left Docked Inspector & Telemetry Panel ----------
            ScrollView {
                id: leftDockScroll
                Layout.preferredWidth: 288
                Layout.minimumWidth: 272
                Layout.maximumWidth: 310
                Layout.fillHeight: true
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                ColumnLayout {
                    width: leftDockScroll.availableWidth
                    spacing: 6

                    // Card 1: LAN Discovery & Connection
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: connCol.implicitHeight + 16
                        color: "#ffffff"
                        border.color: "#cbd5e1"
                        radius: 6

                        ColumnLayout {
                            id: connCol
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 6

                            SectionHeader {
                                titleText: qsTr("LAN Server (mDNS):")
                                accentColor: "#2563eb"
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 5

                                ComboBox {
                                    id: mdnsCombo
                                    Layout.fillWidth: true
                                    implicitHeight: 28
                                    font.pixelSize: 11
                                    model: AppController.discoveredServers
                                    textRole: "display"
                                    displayText: AppController.discoveredServers.length > 0
                                                 ? currentText
                                                 : (AppController.scanning
                                                    ? qsTr("Scanning LAN...")
                                                    : qsTr("No mDNS server found (use IP)"))
                                    onActivated: function(idx) {
                                        AppController.selectDiscoveredServer(idx)
                                    }
                                }

                                Button {
                                    implicitHeight: 28
                                    leftPadding: 8
                                    rightPadding: 8
                                    font.pixelSize: 11
                                    text: AppController.scanning ? qsTr("Scanning...") : qsTr("Scan LAN")
                                    enabled: !AppController.scanning
                                    onClicked: AppController.scanLanServers()
                                }
                            }

                            GridLayout {
                                Layout.fillWidth: true
                                columns: 2
                                columnSpacing: 6
                                rowSpacing: 2

                                Label {
                                    text: qsTr("Host:")
                                    font.pixelSize: 11
                                    color: "#475569"
                                    Layout.fillWidth: true
                                }
                                Label {
                                    text: qsTr("Port:")
                                    font.pixelSize: 11
                                    color: "#475569"
                                    Layout.preferredWidth: 68
                                }

                                TextField {
                                    id: hostField
                                    Layout.fillWidth: true
                                    implicitHeight: 28
                                    font.pixelSize: 12
                                    text: AppController.serverHost
                                    enabled: !AppController.connected && !AppController.connecting
                                    selectByMouse: true
                                    onEditingFinished: AppController.serverHost = text
                                }

                                TextField {
                                    id: portField
                                    Layout.preferredWidth: 68
                                    implicitHeight: 28
                                    font.pixelSize: 12
                                    text: AppController.serverPort.toString()
                                    enabled: !AppController.connected && !AppController.connecting
                                    selectByMouse: true
                                    validator: IntValidator { bottom: 1; top: 65535 }
                                    onEditingFinished: AppController.serverPort = parseInt(text) || 9000
                                }
                            }

                            Button {
                                Layout.fillWidth: true
                                implicitHeight: 30
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                                text: (AppController.connected || AppController.connecting)
                                      ? qsTr("Disconnect")
                                      : qsTr("Connect & Stream")
                                highlighted: !AppController.connected && !AppController.connecting
                                onClicked: {
                                    AppController.serverHost = hostField.text
                                    AppController.serverPort = parseInt(portField.text) || 9000
                                    AppController.toggleConnect()
                                }
                            }
                        }
                    }

                    // Card 2: Capture, H.264 Encoder & Return View
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: capCol.implicitHeight + 16
                        color: "#ffffff"
                        border.color: "#cbd5e1"
                        radius: 6

                        ColumnLayout {
                            id: capCol
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 6

                            SectionHeader {
                                titleText: qsTr("Input Source:")
                                accentColor: "#0284c7"
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 5

                                ComboBox {
                                    id: sourceCombo
                                    Layout.fillWidth: true
                                    implicitHeight: 28
                                    font.pixelSize: 11
                                    model: AppController.videoSources
                                    currentIndex: AppController.currentSourceIndex
                                    onModelChanged: {
                                        if (AppController.currentSourceIndex >= 0
                                                && AppController.currentSourceIndex < count)
                                            currentIndex = AppController.currentSourceIndex
                                    }
                                    onActivated: applySettings()
                                }

                                Button {
                                    implicitHeight: 28
                                    leftPadding: 8
                                    rightPadding: 8
                                    font.pixelSize: 11
                                    text: qsTr("Refresh")
                                    onClicked: AppController.refreshVideoSources()
                                }
                            }

                            GridLayout {
                                Layout.fillWidth: true
                                columns: 3
                                columnSpacing: 5
                                rowSpacing: 2

                                Label {
                                    text: qsTr("Resolution:")
                                    font.pixelSize: 11
                                    color: "#475569"
                                    Layout.fillWidth: true
                                }
                                Label {
                                    text: qsTr("FPS:")
                                    font.pixelSize: 11
                                    color: "#475569"
                                    Layout.preferredWidth: 58
                                }
                                Label {
                                    text: qsTr("Bitrate:")
                                    font.pixelSize: 11
                                    color: "#475569"
                                    Layout.preferredWidth: 88
                                }

                                ComboBox {
                                    id: resCombo
                                    Layout.fillWidth: true
                                    implicitHeight: 27
                                    font.pixelSize: 11
                                    model: ["1280x720", "640x480", "1920x1080"]
                                    currentIndex: 0
                                    onActivated: applySettings()
                                }

                                ComboBox {
                                    id: fpsCombo
                                    Layout.preferredWidth: 58
                                    implicitHeight: 27
                                    font.pixelSize: 11
                                    model: ["30", "60", "15"]
                                    currentIndex: 0
                                    onActivated: applySettings()
                                }

                                ComboBox {
                                    id: bitrateCombo
                                    Layout.preferredWidth: 88
                                    implicitHeight: 27
                                    font.pixelSize: 11
                                    model: ["4000 kbps", "2000 kbps", "8000 kbps"]
                                    currentIndex: 0
                                    onActivated: applySettings()
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                height: 1
                                color: "#f1f5f9"
                            }

                            Label {
                                text: qsTr("Return View:")
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                color: "#334155"
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 5

                                ComboBox {
                                    id: effectCombo
                                    Layout.fillWidth: true
                                    implicitHeight: 28
                                    font.pixelSize: 11
                                    model: ["swapped", "merged_or_source", "split_compare", "source_only"]
                                    displayText: root.returnViewLabel(currentText)
                                    delegate: ItemDelegate {
                                        width: effectCombo.width
                                        font.pixelSize: 11
                                        text: root.returnViewLabel(modelData)
                                        highlighted: effectCombo.highlightedIndex === index
                                    }
                                    Component.onCompleted: {
                                        var idx = model.indexOf(AppController.effectMode)
                                        if (idx >= 0)
                                            currentIndex = idx
                                    }
                                    Connections {
                                        target: AppController
                                        function onConnectionStateChanged() {
                                            var idx = effectCombo.model.indexOf(AppController.effectMode)
                                            if (idx >= 0 && effectCombo.currentIndex !== idx)
                                                effectCombo.currentIndex = idx
                                        }
                                    }
                                    onActivated: AppController.selectEffectMode(currentText)
                                }

                                Button {
                                    implicitHeight: 28
                                    leftPadding: 8
                                    rightPadding: 8
                                    font.pixelSize: 11
                                    text: qsTr("Force IDR")
                                    enabled: AppController.connected
                                    onClicked: AppController.requestKeyframe()
                                }
                            }
                        }
                    }

                    // Card 3: Compact Real-Time Telemetry Grid
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: teleCol.implicitHeight + 16
                        color: "#ffffff"
                        border.color: "#cbd5e1"
                        radius: 6

                        ColumnLayout {
                            id: teleCol
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 6

                            SectionHeader {
                                titleText: qsTr("Live Telemetry")
                                accentColor: "#16a34a"
                            }

                            GridLayout {
                                Layout.fillWidth: true
                                columns: 2
                                columnSpacing: 5
                                rowSpacing: 5

                                MetricTile {
                                    labelText: qsTr("Uplink (TX)")
                                    valueText: qsTr("%1 fps · %2 kbps")
                                               .arg(AppController.txFps.toFixed(1))
                                               .arg(AppController.txBitrateKbps)
                                    valueColor: "#1d4ed8"
                                }

                                MetricTile {
                                    labelText: qsTr("Downlink (RX)")
                                    valueText: qsTr("%1 fps · %2 kbps")
                                               .arg(AppController.rxFps.toFixed(1))
                                               .arg(AppController.rxBitrateKbps)
                                    valueColor: "#15803d"
                                }

                                MetricTile {
                                    labelText: qsTr("Network RTT")
                                    valueText: qsTr("%1 ms").arg(AppController.rttMs)
                                    valueColor: "#0f172a"
                                }

                                MetricTile {
                                    labelText: qsTr("Video Latency")
                                    valueText: qsTr("%1 ms").arg(AppController.videoLatencyMs)
                                    valueColor: "#b45309"
                                }

                                MetricTile {
                                    Layout.columnSpan: 2
                                    labelText: qsTr("Frames (TX / RX / Dropped)")
                                    valueText: "%1  /  %2  /  %3"
                                               .arg(AppController.txFrames)
                                               .arg(AppController.rxFrames)
                                               .arg(AppController.droppedFrames)
                                    valueColor: AppController.droppedFrames > 0 ? "#b91c1c" : "#334155"
                                }
                            }
                        }
                    }
                }
            }

            // ---------- Right Monitor Stage (Dual Side-by-Side OR Focus + PiP) ----------
            Item {
                id: monitorStage
                Layout.fillWidth: true
                Layout.fillHeight: true

                // Monitor 1: Local Capture Card (Left half in Dual mode, PiP corner in Focus mode)
                Rectangle {
                    id: localMonitorCard
                    z: root.focusRemoteLayout ? 3 : 1
                    x: root.focusRemoteLayout ? (monitorStage.width - width - 12) : 0
                    y: root.focusRemoteLayout ? (monitorStage.height - height - 12) : 0
                    width: root.focusRemoteLayout
                           ? Math.min(260, Math.max(190, monitorStage.width * 0.27))
                           : Math.floor((monitorStage.width - 6) / 2)
                    height: root.focusRemoteLayout
                            ? Math.round(width * 9 / 16) + 26
                            : monitorStage.height
                    color: "#ffffff"
                    border.color: root.focusRemoteLayout ? "#64748b" : "#cbd5e1"
                    border.width: 1
                    radius: 6
                    clip: true

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 0

                        // Slim light monitor header strip
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 26
                            color: "#f8fafc"

                            Rectangle {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                height: 1
                                color: "#e2e8f0"
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 8
                                spacing: 6

                                Rectangle {
                                    width: 7
                                    height: 7
                                    radius: 3.5
                                    color: AppController.capturing ? "#2563eb" : "#94a3b8"
                                }

                                Label {
                                    text: qsTr("LOCAL CAPTURE (%1 @ %2fps)")
                                          .arg(AppController.resolutionPreset)
                                          .arg(AppController.targetFps)
                                    font.pixelSize: 11
                                    font.weight: Font.DemiBold
                                    color: "#1e293b"
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                            }
                        }

                        // Video viewport well
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.margins: 1
                            color: "#1e293b"

                            VideoOutput {
                                id: localVideoOutput
                                anchors.fill: parent
                                fillMode: VideoOutput.PreserveAspectFit
                                Component.onCompleted: AppController.setLocalVideoSink(localVideoOutput.videoSink)
                            }
                        }
                    }
                }

                // Monitor 2: Remote Processed Return Card (Right half in Dual mode, Full stage in Focus mode)
                Rectangle {
                    id: remoteMonitorCard
                    z: 2
                    x: root.focusRemoteLayout ? 0 : (localMonitorCard.width + 6)
                    y: 0
                    width: root.focusRemoteLayout
                           ? monitorStage.width
                           : (monitorStage.width - localMonitorCard.width - 6)
                    height: monitorStage.height
                    color: "#ffffff"
                    border.color: AppController.connected ? "#22c55e" : "#cbd5e1"
                    border.width: AppController.connected ? 2 : 1
                    radius: 6
                    clip: true

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 0

                        // Slim light monitor header strip
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 26
                            color: AppController.connected ? "#f0fdf4" : "#f8fafc"

                            Rectangle {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                height: 1
                                color: AppController.connected ? "#bbf7d0" : "#e2e8f0"
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 8
                                spacing: 6

                                Rectangle {
                                    width: 7
                                    height: 7
                                    radius: 3.5
                                    color: AppController.connected ? "#16a34a" : "#94a3b8"
                                }

                                Label {
                                    text: qsTr("REMOTE PROCESSED RETURN (UDP Raw H.264)")
                                    font.pixelSize: 11
                                    font.weight: Font.DemiBold
                                    color: AppController.connected ? "#166534" : "#1e293b"
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }

                                Label {
                                    visible: AppController.connected
                                    text: "%1 fps · %2 ms"
                                          .arg(AppController.rxFps.toFixed(1))
                                          .arg(AppController.videoLatencyMs)
                                    font.pixelSize: 11
                                    font.weight: Font.Medium
                                    color: "#15803d"
                                }
                            }
                        }

                        // Video viewport well
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.margins: 1
                            color: "#1e293b"

                            VideoOutput {
                                id: remoteVideoOutput
                                anchors.fill: parent
                                fillMode: VideoOutput.PreserveAspectFit
                                Component.onCompleted: AppController.setRemoteVideoSink(remoteVideoOutput.videoSink)
                            }

                            // Clean light empty-state card inside viewport when idle
                            Rectangle {
                                anchors.centerIn: parent
                                width: Math.min(parent.width - 32, 420)
                                height: emptyCol.implicitHeight + 28
                                radius: 8
                                color: "#f8fafc"
                                border.color: "#cbd5e1"
                                visible: !AppController.connected || AppController.rxFrames === 0

                                ColumnLayout {
                                    id: emptyCol
                                    anchors.centerIn: parent
                                    width: parent.width - 28
                                    spacing: 6

                                    Label {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.WordWrap
                                        text: AppController.connected
                                              ? qsTr("Waiting for downstream H.264 IDR frame...")
                                              : qsTr("Not Connected to Remote Server")
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                        color: "#1e293b"
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.WordWrap
                                        text: qsTr("Enable 'Remote source (LAN)' in DeepFaceLive and click 'Connect & Stream'")
                                        font.pixelSize: 12
                                        color: "#64748b"
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // ==================== 3. Ultra-Slim Workbench Status Footer ====================
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 24
            color: "#ffffff"

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                height: 1
                color: "#cbd5e1"
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 14

                Label {
                    text: "%1:%2".arg(AppController.serverHost).arg(AppController.serverPort)
                    font.pixelSize: 11
                    color: "#475569"
                }

                Rectangle { width: 1; height: 12; color: "#e2e8f0" }

                Label {
                    text: qsTr("TX: %1 fps (%2 kbps)")
                          .arg(AppController.txFps.toFixed(1))
                          .arg(AppController.txBitrateKbps)
                    font.pixelSize: 11
                    color: "#1d4ed8"
                }

                Label {
                    text: qsTr("RX: %1 fps (%2 kbps)")
                          .arg(AppController.rxFps.toFixed(1))
                          .arg(AppController.rxBitrateKbps)
                    font.pixelSize: 11
                    color: "#15803d"
                }

                Label {
                    text: qsTr("Ping RTT: %1 ms").arg(AppController.rttMs)
                    font.pixelSize: 11
                    color: "#475569"
                }

                Label {
                    text: qsTr("Round-Trip Video Latency: %1 ms").arg(AppController.videoLatencyMs)
                    font.pixelSize: 11
                    font.weight: Font.Medium
                    color: "#b45309"
                }

                Item { Layout.fillWidth: true }

                Label {
                    text: "%1 | ".arg(AppController.platformName)
                          + qsTr("Qt %1 | v%2").arg(AppController.qtVersion).arg(AppController.appVersion)
                    font.pixelSize: 11
                    color: "#64748b"
                }
            }
        }
    }

    // ==================== Light-Themed Auto-Update Modal Dialog ====================
    Dialog {
        id: updateDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 490
        modal: true
        padding: 16
        visible: AppController.updateDialogVisible
        closePolicy: AppController.updateDownloading
                     ? Popup.NoAutoClose
                     : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)
        onClosed: AppController.closeUpdateDialog()

        background: Rectangle {
            color: "#ffffff"
            border.color: "#cbd5e1"
            border.width: 1
            radius: 8
        }

        header: Rectangle {
            color: "#f8fafc"
            height: 42
            radius: 8
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 8
                color: "#f8fafc"
            }
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: "#e2e8f0"
            }
            Label {
                anchors.left: parent.left
                anchors.leftMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Software Update")
                font.pixelSize: 14
                font.weight: Font.Bold
                color: "#0f172a"
            }
        }

        contentItem: ColumnLayout {
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 16

                Label {
                    text: qsTr("Current Version: v%1").arg(AppController.appVersion)
                    font.pixelSize: 12
                    color: "#475569"
                }

                Label {
                    visible: AppController.updateAvailable
                    text: qsTr("Latest Version: v%1").arg(AppController.latestVersion)
                    font.pixelSize: 12
                    font.weight: Font.Bold
                    color: "#15803d"
                }
            }

            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: AppController.updateStatusText.length > 0
                text: AppController.updateStatusText
                font.pixelSize: 12
                color: "#1e293b"
            }

            Label {
                Layout.fillWidth: true
                visible: AppController.updateAvailable && AppController.updateAssetName.length > 0
                text: qsTr("Package: %1 (%2 MB)")
                      .arg(AppController.updateAssetName)
                      .arg(AppController.updateSizeMb.toFixed(1))
                font.pixelSize: 11
                color: "#64748b"
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 5
                visible: AppController.updateAvailable && AppController.updateReleaseNotes.length > 0

                Label {
                    text: qsTr("Release Notes:")
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    color: "#334155"
                }

                ScrollView {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 150
                    clip: true
                    background: Rectangle {
                        color: "#f8fafc"
                        border.color: "#cbd5e1"
                        radius: 6
                    }

                    TextArea {
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.Wrap
                        font.pixelSize: 12
                        text: AppController.updateReleaseNotes
                        color: "#1e293b"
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
                spacing: 8

                Button {
                    implicitHeight: 28
                    font.pixelSize: 12
                    visible: AppController.updateAvailable && !AppController.updateBusy && !AppController.updateForce
                    text: qsTr("Skip This Version")
                    onClicked: AppController.skipUpdateVersion()
                }

                Item { Layout.fillWidth: true }

                Button {
                    implicitHeight: 28
                    font.pixelSize: 12
                    visible: !AppController.updateAvailable && !AppController.updateBusy
                    text: qsTr("Check Again")
                    onClicked: AppController.checkForUpdates()
                }

                Button {
                    implicitHeight: 28
                    font.pixelSize: 12
                    visible: AppController.updateDownloading
                    text: qsTr("Cancel Download")
                    onClicked: AppController.cancelUpdateDownload()
                }

                Button {
                    implicitHeight: 28
                    font.pixelSize: 12
                    visible: !AppController.updateDownloading
                    enabled: !AppController.updateBusy || AppController.updateChecking
                    text: AppController.updateAvailable ? qsTr("Later") : qsTr("Close")
                    onClicked: AppController.closeUpdateDialog()
                }

                Button {
                    implicitHeight: 28
                    font.pixelSize: 12
                    visible: AppController.updateAvailable && !AppController.updateDownloading
                    enabled: !AppController.updateBusy
                    highlighted: true
                    text: qsTr("Update Now")
                    onClicked: AppController.startUpdate()
                }
            }
        }
    }
}
