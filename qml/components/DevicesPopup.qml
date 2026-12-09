import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Everplay

// "Play on a device": this computer and the other devices signed in to the same Everplay account that are
// connected now, with what each plays. Picking one moves the music there (Online.playOn); while a device is
// controlled from here, its track, position, controls and volume are on top.
Popup {
    id: root
    width: 380
    padding: 18
    margins: 12
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    readonly property var device: Online.remote
    readonly property bool controlling: Online.remoteId !== ""

    // The controlled device says where it is now and then; in between its position moves on here.
    property real now: Date.now()
    Timer {
        interval: 500
        repeat: true
        running: root.visible && root.controlling
        onTriggered: root.now = Date.now()
    }
    function positionOf(d) {
        if (!d || !d.known)
            return 0
        const moved = d.playing ? Math.max(0, (now - d.since) / 1000) : 0
        return Math.min(d.duration || 0, (d.position || 0) + moved)
    }

    background: Rectangle {
        radius: Theme.r(20)
        color: Theme.surfaceHi
        border.width: 1
        border.color: Theme.panelBorder
    }
    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.ms(180) }
        NumberAnimation { property: "scale"; from: 0.96; to: 1; duration: Theme.ms(280); easing.type: Easing.OutBack }
    }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.ms(140) } }

    component DeviceRow: Rectangle {
        id: row
        property string name: ""
        property string subtitle: ""
        property string icon: "devices"
        property bool current: false
        property bool playing: false
        signal clicked

        Layout.fillWidth: true
        implicitHeight: 58
        radius: Theme.r(12)
        color: current ? Theme.alpha(Theme.accent, 0.14) : rowMouse.containsMouse ? Theme.fill : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.fast } }

        RowLayout {
            anchors.fill: parent
            anchors.margins: 10
            spacing: 12
            Rectangle {
                Layout.preferredWidth: 38
                Layout.preferredHeight: 38
                radius: 19
                color: Theme.alpha(row.current ? Theme.accent : Theme.text, 0.12)
                Icon {
                    anchors.centerIn: parent
                    name: row.icon
                    size: 18
                    color: row.current ? Theme.accent : Theme.textDim
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1
                Text {
                    Layout.fillWidth: true
                    text: row.name
                    color: row.current ? Theme.accent : Theme.text
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    text: row.subtitle
                    color: Theme.textDim
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
            }
            Icon {
                visible: row.playing
                name: "playCircle"
                size: 16
                color: Theme.accent
            }
        }
        MouseArea {
            id: rowMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: row.clicked()
        }
    }

    function nowPlaying(title, artist) {
        if (!title)
            return qsTr("Nothing playing")
        return artist ? title + " — " + artist : title
    }

    contentItem: ColumnLayout {
        spacing: 10

        Text {
            text: qsTr("Play on a device")
            color: Theme.text
            font.family: Theme.fontDisplay
            font.pixelSize: 18
            font.weight: Font.Bold
        }

        // ---- the device controlled from here ----
        ColumnLayout {
            Layout.fillWidth: true
            visible: root.controlling
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ArtCover {
                    Layout.preferredWidth: 56
                    Layout.preferredHeight: 56
                    radius: Theme.r(10)
                    colorA: Theme.accent
                    colorB: Theme.accent2
                    decorated: false
                    source: root.device.cover || ""
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Text {
                        Layout.fillWidth: true
                        text: root.device.title || qsTr("Nothing playing")
                        color: Theme.text
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: root.device.artist || ""
                        color: Theme.textDim
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Playing on %1").arg(root.device.name || "")
                        color: Theme.accent
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                }
            }

            ProgressSlider {
                Layout.fillWidth: true
                enabled: (root.device.duration || 0) > 0
                value: (root.device.duration || 0) > 0 ? root.positionOf(root.device) / root.device.duration : 0
                labelFor: function(v) { return Theme.formatTime(v * (root.device.duration || 0)) }
                onMoved: v => Online.remoteCommand("seek", v * (root.device.duration || 0))
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                IconButton { icon: "prev"; iconSize: 20; onClicked: Online.remoteCommand("previous") }
                IconButton {
                    icon: root.device.playing ? "pause" : "play"
                    iconSize: 22
                    active: true
                    onClicked: Online.remoteCommand(root.device.playing ? "pause" : "play")
                }
                IconButton { icon: "next"; iconSize: 20; onClicked: Online.remoteCommand("next") }
                Item { Layout.fillWidth: true }
                Icon { name: "volumeUp"; size: 17; color: Theme.textDim }
                ProgressSlider {
                    Layout.preferredWidth: 96
                    value: root.device.volume !== undefined ? root.device.volume : 1
                    labelFor: function(v) { return Math.round(v * 100) + "%" }
                    onMoved: v => Online.remoteCommand("volume", v)
                }
            }

            // ---- what plays there next: click one to jump to it ----
            ColumnLayout {
                Layout.fillWidth: true
                visible: (root.device.queue || []).length > 0
                spacing: 4
                Text {
                    text: qsTr("Up next")
                    color: Theme.textDim
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.6
                    font.capitalization: Font.AllUppercase
                }
                ListView {
                    id: upNext
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(contentHeight, 200)
                    clip: true
                    interactive: contentHeight > height
                    boundsBehavior: Flickable.StopAtBounds
                    model: root.device.queue || []
                    delegate: Rectangle {
                        id: queued
                        required property var modelData
                        required property int index
                        width: ListView.view.width
                        height: 44
                        radius: Theme.r(10)
                        color: queuedMouse.containsMouse ? Theme.fill : "transparent"
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            spacing: 10
                            ArtCover {
                                Layout.preferredWidth: 32
                                Layout.preferredHeight: 32
                                radius: Theme.r(6)
                                seed: queued.index
                                colorA: Theme.accent
                                colorB: Theme.accent2
                                decorated: false
                                source: queued.modelData.cover || ""
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Text {
                                    Layout.fillWidth: true
                                    text: queued.modelData.title
                                    color: Theme.text
                                    font.pixelSize: 13
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: queued.modelData.artist || ""
                                    color: Theme.textDim
                                    font.pixelSize: 11
                                    elide: Text.ElideRight
                                }
                            }
                            Text {
                                text: queued.modelData.duration > 0 ? Theme.formatTime(queued.modelData.duration) : ""
                                color: Theme.textFaint
                                font.pixelSize: 11
                                font.features: { "tnum": 1 }
                            }
                        }
                        MouseArea {
                            id: queuedMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: Online.remoteJump(queued.index)
                        }
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: (root.device.queueLeft || 0) > (root.device.queue || []).length
                    text: qsTr("%n more", "", (root.device.queueLeft || 0) - (root.device.queue || []).length)
                    color: Theme.textFaint
                    font.pixelSize: 11
                }
            }

            Flow {
                Layout.fillWidth: true
                spacing: 8
                PillButton {
                    text: qsTr("Play on this computer")
                    icon: "download"
                    kind: "secondary"
                    fontSize: 13
                    onClicked: Online.playHere()
                }
                PillButton {
                    text: qsTr("Equalizer")
                    icon: "equalizer"
                    kind: "ghost"
                    fontSize: 13
                    onClicked: {
                        root.close()
                        Nav.navigate("equalizer")
                    }
                }
                PillButton {
                    text: qsTr("Disconnect")
                    kind: "ghost"
                    fontSize: 13
                    onClicked: Online.stopControlling()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 4
                height: 1
                color: Theme.hairline
            }
        }

        // ---- the devices ----
        DeviceRow {
            name: qsTr("This computer")
            icon: "music"
            subtitle: root.nowPlaying(Player.hasTrack ? Player.title : "", Player.artist)
            current: !root.controlling
            playing: Player.playing
            onClicked: if (root.controlling) Online.playHere()
        }
        Repeater {
            model: Online.otherDevices
            DeviceRow {
                required property var modelData
                name: modelData.name
                icon: "devices"
                subtitle: root.nowPlaying(modelData.title, modelData.artist)
                current: modelData.id === Online.remoteId
                playing: modelData.playing && modelData.title !== ""
                onClicked: Online.playOn(modelData.id)
            }
        }

        Text {
            Layout.fillWidth: true
            visible: Online.otherDevices.length === 0
            text: Online.registered
                  ? qsTr("No other device is connected. Open Everplay on another device signed in to the same Everplay account.")
                  : qsTr("Sign in to your Everplay account on your devices to play on one from another.")
            color: Theme.textDim
            font.pixelSize: 13
            wrapMode: Text.WordWrap
        }
    }
}
