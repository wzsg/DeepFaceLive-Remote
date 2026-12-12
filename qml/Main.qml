import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import DeepFaceLive.Remote

ApplicationWindow {
    id: root
    width: 960
    height: 600
    minimumWidth: 640
    minimumHeight: 420
    visible: true
    title: qsTr("DeepFaceLive Remote")

    palette.window: "#16181d"
    palette.windowText: "#eef1f6"
    palette.base: "#1f232b"
    palette.text: "#eef1f6"
    palette.button: "#282e39"
    palette.buttonText: "#eef1f6"
    palette.accent: "#4f8cff"

    ColumnLayout {
        anchors.centerIn: parent
        spacing: 20
        width: Math.min(parent.width - 64, 520)

        Label {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("DeepFaceLive Remote")
            font.pixelSize: 28
            font.weight: Font.DemiBold
        }

        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            opacity: 0.78
            text: qsTr("Cross-platform C++20 + Qt 6 Quick + vcpkg skeleton is ready.")
        }

        Frame {
            Layout.fillWidth: true
            padding: 16

            GridLayout {
                anchors.fill: parent
                columns: 2
                columnSpacing: 16
                rowSpacing: 8

                Label { text: qsTr("App Version:"); opacity: 0.7 }
                Label { text: AppController.appVersion; font.family: "monospace" }

                Label { text: qsTr("Qt Runtime:"); opacity: 0.7 }
                Label { text: AppController.qtVersion; font.family: "monospace" }

                Label { text: qsTr("Platform:"); opacity: 0.7 }
                Label { text: AppController.platformName; Layout.fillWidth: true; elide: Text.ElideRight }
            }
        }

        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: 12

            Button {
                text: qsTr("Test C++ <-> QML (%1)").arg(AppController.clickCount)
                highlighted: true
                onClicked: AppController.incrementCounter()
            }
        }
    }
}
