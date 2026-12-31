import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Everplay

// Another computer of the home network asks to be linked (Lan.requestName): allowed once, it may see what
// plays here and control it from then on.
Popup {
    id: root

    anchors.centerIn: Overlay.overlay
    width: Math.min(460, (Overlay.overlay ? Overlay.overlay.width : 500) - 40)
    modal: true
    focus: true
    padding: 26
    closePolicy: Popup.NoAutoClose
    background: Rectangle {
        radius: Theme.r(22)
        color: Theme.surfaceHi
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.07)
    }
    Overlay.modal: Rectangle { color: "#88000000" }

    contentItem: ColumnLayout {
        spacing: 14
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Icon { name: "devices"; size: 22; color: Theme.accent }
            Text {
                Layout.fillWidth: true
                text: qsTr("%1 wants to connect").arg(Lan.requestName)
                color: Theme.text
                font.pixelSize: 18
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }
        }
        Text {
            Layout.fillWidth: true
            text: qsTr("It is on the same network. Once allowed, it sees what plays here and can control it, and you can do the same with it. Allow it only if you know this computer.")
            color: Theme.textDim
            font.pixelSize: 13
            wrapMode: Text.WordWrap
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Item { Layout.fillWidth: true }
            PillButton {
                kind: "ghost"
                text: qsTr("Don't allow")
                fontSize: 13
                implicitHeight: 38
                onClicked: Lan.answer(false)
            }
            PillButton {
                text: qsTr("Allow")
                fontSize: 13
                implicitHeight: 38
                onClicked: Lan.answer(true)
            }
        }
    }
}
