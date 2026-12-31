import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Everplay

// "Play on a device": this computer, the other devices signed in to the same Everplay account that are connected
// now and the computers found on the home network, with what each plays. Picking one moves the music there
// (Online.playOn), "Play here too" plays on it as well (Online.setTogether); while a device is controlled from
// here, its track, position, controls and volume are on top.
Popup {
    id: root
    width: 420
    padding: 18
    margins: 12
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    readonly property var device: Online.remote
    readonly property bool controlling: Online.remoteId !== ""
    readonly property bool following: Online.leaderName !== ""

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

    // A device: a click moves the music there; the button on the right plays on it as well.
    component DeviceRow: Rectangle {
        id: row
        property string name: ""
        property string subtitle: ""
        property string icon: "devices"
        property bool current: false
        property bool playing: false
        property bool canJoin: false       // shows the "play here too" button
        property bool joined: false
        property bool sliderShown: false
        property bool delayShown: false
        property real volume: 1
        property int delay: 0
        signal clicked
        signal joinClicked
        signal volumePicked(real v)
        signal delayPicked(int ms)

        Layout.fillWidth: true
        implicitHeight: rowContent.implicitHeight + 20
        radius: Theme.r(12)
        color: current || joined ? Theme.alpha(Theme.accent, 0.14) : rowMouse.containsMouse ? Theme.fill : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.fast } }

        MouseArea {
            id: rowMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: row.clicked()
        }
        ColumnLayout {
            id: rowContent
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 10 }
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Rectangle {
                    Layout.preferredWidth: 38
                    Layout.preferredHeight: 38
                    radius: 19
                    color: Theme.alpha(row.current || row.joined ? Theme.accent : Theme.text, 0.12)
                    Icon {
                        anchors.centerIn: parent
                        name: row.icon
                        size: 18
                        color: row.current || row.joined ? Theme.accent : Theme.textDim
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Text {
                        Layout.fillWidth: true
                        text: row.name
                        color: row.current || row.joined ? Theme.accent : Theme.text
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
                    visible: row.playing && !row.canJoin
                    name: "playCircle"
                    size: 16
                    color: Theme.accent
                }
                PillButton {
                    visible: row.canJoin
                    implicitHeight: 32
                    fontSize: 12
                    icon: row.joined ? "check" : "add"
                    text: row.joined ? qsTr("Together") : qsTr("Play here too")
                    kind: row.joined ? "primary" : "secondary"
                    onClicked: row.joinClicked()
                }
            }
            RowLayout {
                visible: row.sliderShown
                Layout.fillWidth: true
                Layout.leftMargin: 50
                spacing: 10
                Icon { name: "volumeUp"; size: 16; color: Theme.textDim }
                ProgressSlider {
                    Layout.fillWidth: true
                    value: row.volume
                    labelFor: function(v) { return Math.round(v * 100) + "%" }
                    onMoved: v => row.volumePicked(v)
                }
            }
            // For speakers that lag behind (Bluetooth): this device plays a little earlier or later.
            RowLayout {
                visible: row.delayShown
                Layout.fillWidth: true
                Layout.leftMargin: 50
                spacing: 4
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Sound shift: %1 ms").arg((row.delay > 0 ? "+" : "") + row.delay)
                    color: Theme.textDim
                    font.pixelSize: 12
                }
                IconButton { icon: "minus"; iconSize: 14; onClicked: row.delayPicked(row.delay - 10) }
                IconButton { icon: "add"; iconSize: 14; onClicked: row.delayPicked(row.delay + 10) }
            }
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
                    visible: root.device.modern === true && !!root.device.title
                    text: qsTr("Start radio")
                    icon: "radio"
                    kind: "ghost"
                    fontSize: 13
                    onClicked: Online.remoteCommand("radio")
                }
                PillButton {
                    text: qsTr("Equalizer")
                    icon: "equalizer"
                    kind: "ghost"
                    fontSize: 13
                    onClicked: {
                        root.close()
                        Online.eqDevice = Online.remoteId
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
        RowLayout {
            Layout.fillWidth: true
            visible: root.following
            spacing: 10
            Text {
                Layout.fillWidth: true
                text: qsTr("Playing together with %1").arg(Online.leaderName)
                color: Theme.accent
                font.pixelSize: 13
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }
            PillButton {
                text: qsTr("Disconnect")
                kind: "secondary"
                implicitHeight: 34
                fontSize: 13
                onClicked: Online.leaveTogether()
            }
        }
        DeviceRow {
            name: qsTr("This computer")
            icon: "music"
            subtitle: root.nowPlaying(Player.hasTrack ? Player.title : "", Player.artist)
            current: !root.controlling
            playing: Player.playing
            canJoin: root.controlling && root.device.modern === true
            sliderShown: Online.together.length > 0
            volume: Player.muted ? 0 : Player.volume
            onClicked: if (root.controlling) Online.playHere()
            onJoinClicked: Online.setTogether(Online.remoteId, true)
            onVolumePicked: v => { Player.muted = false; Player.volume = v }
        }
        Repeater {
            // by id: the list itself changes with everything the devices do
            readonly property string ids: Online.otherDevices.map(d => d.id).join("|")
            model: ids === "" ? [] : ids.split("|")
            DeviceRow {
                id: other
                required property string modelData
                readonly property var d: Online.otherDevices.find(x => x.id === modelData) || ({})
                name: d.name || ""
                subtitle: root.nowPlaying(d.title, d.artist)
                current: modelData === Online.remoteId
                playing: d.playing === true && !!d.title
                joined: Online.together.indexOf(modelData) >= 0
                canJoin: !root.following && !current && (joined || d.modern === true) && !Online.inRoom
                sliderShown: joined
                delayShown: joined
                volume: d.volume !== undefined ? d.volume : 1
                delay: joined ? Online.deviceDelay(modelData) : 0
                onClicked: Online.playOn(modelData)
                onJoinClicked: Online.setTogether(modelData, !joined)
                onVolumePicked: v => Online.deviceCommand(modelData, "volume", v)
                onDelayPicked: ms => { Online.setDeviceDelay(modelData, ms); delay = Qt.binding(() => joined ? Online.deviceDelay(modelData) : 0) }
            }
        }

        // ---- found on the home network, not linked yet ----
        Repeater {
            model: Lan.found
            RowLayout {
                id: foundRow
                required property var modelData
                Layout.fillWidth: true
                Layout.leftMargin: 10
                Layout.rightMargin: 10
                spacing: 12
                Icon { name: "devices"; size: 18; color: Theme.textFaint }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Text {
                        Layout.fillWidth: true
                        text: foundRow.modelData.name
                        color: Theme.text
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Text {
                        Layout.fillWidth: true
                        text: foundRow.modelData.waiting ? qsTr("Allow it on that computer") : qsTr("On the same network")
                        color: Theme.textDim
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }
                }
                PillButton {
                    implicitHeight: 32
                    fontSize: 12
                    kind: "secondary"
                    text: qsTr("Connect")
                    busy: foundRow.modelData.waiting
                    enabled: !foundRow.modelData.waiting
                    onClicked: Lan.connectTo(foundRow.modelData.id)
                }
            }
        }

        Text {
            Layout.fillWidth: true
            visible: Online.otherDevices.length === 0 && Lan.found.length === 0
            text: Lan.enabled
                  ? qsTr("No other device found. Open Everplay on another computer on the same network, or on a device signed in to the same Everplay account.")
                  : Online.registered
                  ? qsTr("No other device is connected. Open Everplay on another device signed in to the same Everplay account.")
                  : qsTr("Sign in to your Everplay account on your devices to play on one from another.")
            color: Theme.textDim
            font.pixelSize: 13
            wrapMode: Text.WordWrap
        }
    }
}
