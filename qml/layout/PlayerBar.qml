import QtQuick
import QtQuick.Layouts
import QtQuick.Effects
import Everplay

// The player: a floating glass dock along the bottom of the window, tinted by the cover.
Item {
    id: root

    // While another device of the account is played from here, the bar shows and drives that device:
    // its track, time, play / pause, next / previous, shuffle, repeat and volume (Online.remote).
    readonly property bool remote: Online.remoteId !== ""
    readonly property var rs: Online.remote
    property real now: Date.now()
    Timer {
        interval: 500
        repeat: true
        running: root.remote && root.rs.playing === true
        onTriggered: root.now = Date.now()
    }
    readonly property bool shownPlaying: remote ? rs.playing === true : Player.playing
    readonly property real shownDuration: remote ? (rs.duration || 0) : Player.duration
    readonly property real shownPosition: {
        if (!remote)
            return Player.position
        const moved = rs.playing ? Math.max(0, (now - (rs.since || now)) / 1000) : 0
        return Math.min(shownDuration, (rs.position || 0) + moved)
    }
    readonly property bool shownLive: !remote && Player.live
    readonly property real shownVolume: remote ? (rs.volume !== undefined ? rs.volume : 1) : Player.volume
    readonly property bool shownMuted: remote ? rs.muted === true : Player.muted
    readonly property bool shownShuffle: remote ? rs.shuffle === true : Player.shuffle
    readonly property int shownRepeat: remote ? (rs.repeat || 0) : Player.repeatMode
    onRemoteChanged: swap.restart()
    onRsChanged: if (remote && rs.trackId !== shownTrack) { shownTrack = rs.trackId || ""; swap.restart() }
    property string shownTrack: ""

    Connections {
        target: Player
        function onCurrentChanged() { if (!root.remote) swap.restart() }
    }

    ParallelAnimation {
        id: swap
        NumberAnimation { target: cover; property: "scale"; from: 0.82; to: 1; duration: Theme.ms(560); easing.type: Easing.OutBack }
        NumberAnimation { target: info; property: "opacity"; from: 0; to: 1; duration: Theme.ms(420); easing.type: Easing.OutCubic }
        NumberAnimation { target: infoShift; property: "x"; from: 16; to: 0; duration: Theme.ms(600); easing.type: Easing.OutQuint }
    }

    // The dock itself: shadow, glass, a glow of the cover colour from the left
    Rectangle {
        id: dock
        anchors.fill: parent
        radius: Theme.radiusL + 2
        color: Theme.glassHi
        layer.enabled: true
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowBlur: 1.0
            shadowOpacity: 0.55
            shadowVerticalOffset: 10
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: dock.radius
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: Theme.alpha(Theme.accent, 0.22) }
            GradientStop { position: 0.38; color: Theme.alpha(Theme.accent, 0.05) }
            GradientStop { position: 1.0; color: Theme.alpha(Theme.accent2, 0.10) }
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: dock.radius
        color: "transparent"
        border.width: 1
        border.color: Theme.alpha(Theme.text, 0.09)
    }

    // While another device is played from here, or several play at once: which ones
    Rectangle {
        visible: text !== ""
        readonly property string text: {
            if (Online.remoteId !== "")
                return qsTr("Playing on %1").arg(Online.remote.name || "") + (Online.remote.title ? " · " + Online.remote.title : "")
            if (Online.leaderName !== "")
                return qsTr("Playing together with %1").arg(Online.leaderName)
            if (Online.together.length > 0)
                return qsTr("Playing here and on %1").arg(Online.otherDevices.filter(d => Online.together.indexOf(d.id) >= 0).map(d => d.name).join(", "))
            return ""
        }
        id: devicesPill
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.top; bottomMargin: 8 }
        width: remoteRow.implicitWidth + 28
        height: 30
        radius: 15
        color: Theme.accent
        Row {
            id: remoteRow
            anchors.centerIn: parent
            spacing: 8
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: "devices"
                size: 15
                color: Theme.onAccent
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, 440)
                text: devicesPill.text
                color: Theme.onAccent
                font.pixelSize: 13
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: devicesPopup.open()
        }
    }

    // ---- Left: current track ------------------------------------------------
    Item {
        id: left
        anchors { left: parent.left; leftMargin: 14; verticalCenter: parent.verticalCenter }
        width: Math.min(360, root.width * 0.27)
        height: 64

        ArtCover {
            id: cover
            width: 62; height: 62
            anchors.verticalCenter: parent.verticalCenter
            radius: Theme.r(14)
            colorA: root.remote ? Theme.accent : Player.colorA
            colorB: root.remote ? Theme.accent2 : Player.colorB
            seed: Player.seed
            source: root.remote ? (root.rs.cover || "") : Player.cover

            Rectangle {
                anchors.fill: parent
                radius: Theme.r(14)
                color: "#80000000"
                opacity: coverMouse.containsMouse ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                Icon {
                    anchors.centerIn: parent
                    name: "expand"
                    size: 20
                    color: "#ffffff"
                }
            }
            MouseArea {
                id: coverMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.remote ? devicesPopup.open() : Nav.immersive = true
            }
        }

        Column {
            id: info
            anchors {
                left: cover.right; leftMargin: 14
                right: likeBtn.left; rightMargin: 6
                verticalCenter: parent.verticalCenter
            }
            spacing: 3
            transform: Translate { id: infoShift }

            Text {
                width: parent.width
                text: root.remote ? (root.rs.title || qsTr("Nothing playing"))
                                  : Player.hasTrack ? Player.title : qsTr("Nothing playing")
                color: Theme.text
                font.family: Theme.fontDisplay
                font.pixelSize: 16
                font.weight: Font.Bold
                elide: Text.ElideRight
            }
            Row {
                width: parent.width
                spacing: 8
                // During a mix: a short note about the transition
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: Player.transitioning && !root.remote
                    width: mixRow.implicitWidth + 14
                    height: 20
                    radius: 10
                    color: Theme.alpha(Theme.accent, 0.22)
                    Row {
                        id: mixRow
                        anchors.centerIn: parent
                        spacing: 4
                        Icon { name: "mix"; size: 12; color: Theme.accent; anchors.verticalCenter: parent.verticalCenter }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: Player.transitionLabel || qsTr("Mix")
                            color: Theme.accent
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                        }
                    }
                }
                ArtistLink {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(0, parent.width - x)
                    text: root.remote ? (root.rs.artist || "") : Player.artist
                    artistId: root.remote ? "" : Player.artistId
                    linkEnabled: Player.hasTrack && !root.remote
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }
            }
        }

        IconButton {
            id: likeBtn
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            icon: Player.liked ? "heart" : "heartOutline"
            active: Player.liked
            enabled: Player.hasTrack
            visible: !root.remote
            showDot: false
            onClicked: {
                Player.toggleLiked()
                Nav.toast(Player.liked ? qsTr("Added to Liked") : qsTr("Removed from Liked"), "heart")
            }
        }
    }

    // ---- Center: controls and progress ---------------------------------------
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(620, root.width * 0.38)
        spacing: 4

        Row {
            Layout.alignment: Qt.AlignHCenter
            spacing: 12

            IconButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "shuffle"
                iconSize: 19
                active: root.shownShuffle && !Player.inRoom
                enabled: !Player.inRoom   // a listening room plays its queue in order
                opacity: enabled ? 1 : 0.35
                onClicked: root.remote ? Online.remoteCommand("shuffle", !root.shownShuffle)
                                       : Player.shuffle = !Player.shuffle
            }
            IconButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "prev"
                iconSize: 26
                color: Theme.text
                showDot: false
                onClicked: root.remote ? Online.remoteCommand("previous") : Player.previous()
            }
            PlayButton {
                anchors.verticalCenter: parent.verticalCenter
                size: 46
                bgColor: Theme.accent
                fgColor: Theme.onAccent
                playing: root.shownPlaying
                buffering: !root.remote && Player.buffering && Player.hasTrack
                onClicked: root.remote ? Online.remoteCommand(root.shownPlaying ? "pause" : "play") : Player.toggle()
            }
            IconButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "next"
                iconSize: 26
                color: Theme.text
                showDot: false
                onClicked: root.remote ? Online.remoteCommand("next") : Player.next()
            }
            IconButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: root.shownRepeat === 2 ? "repeatOne" : "repeat"
                iconSize: 19
                active: root.shownRepeat > 0 && !Player.inRoom
                enabled: !Player.inRoom
                opacity: enabled ? 1 : 0.35
                onClicked: root.remote ? Online.remoteCommand("repeat", (root.shownRepeat + 1) % 3) : Player.cycleRepeat()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Text {
                Layout.preferredWidth: 40
                horizontalAlignment: Text.AlignRight
                text: root.shownLive ? "" : Theme.formatTime(root.shownPosition)
                color: Theme.textDim
                font.pixelSize: 11
                font.weight: Font.Medium
                font.features: { "tnum": 1 }
            }
            ProgressSlider {
                Layout.fillWidth: true
                enabled: !root.shownLive && (!root.remote || root.shownDuration > 0)
                value: root.shownLive ? 1 : root.shownPosition / Math.max(1, root.shownDuration)
                labelFor: function(v) { return Theme.formatTime(v * root.shownDuration) }
                onMoved: v => root.remote ? Online.remoteCommand("seek", v * root.shownDuration)
                                          : Player.seek(v * Player.duration)
            }
            Text {
                Layout.preferredWidth: 40
                text: root.shownLive ? qsTr("LIVE") : Theme.formatTime(root.shownDuration)
                color: root.shownLive ? Theme.warning : Theme.textDim
                font.pixelSize: 11
                font.weight: root.shownLive ? Font.Bold : Font.Medium
                font.features: { "tnum": 1 }
            }
        }
    }

    // ---- Right: tools in a quiet group, then the volume ------------------------
    Row {
        anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
        spacing: 10

        Visualizer {
            anchors.verticalCenter: parent.verticalCenter
            bars: 10
            barWidth: 3
            spacing: 2
            height: 22
            width: implicitWidth
            minHeight: 3
            visible: !root.remote   // the spectrum is what this computer plays
            opacity: Player.playing ? 1 : 0.3
            Behavior on opacity { NumberAnimation { duration: Theme.ms(500) } }
        }

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: tools.implicitWidth + 8
            height: 44
            radius: 22
            color: Theme.alpha(Theme.text, 0.05)

            Row {
                id: tools
                anchors.centerIn: parent
                IconButton {
                    visible: Online.inRoom
                    icon: "group"
                    iconSize: 18
                    active: true
                    onClicked: Nav.navigate("room")
                }
                IconButton {
                    // Play on another device, or on several at once
                    id: devicesButton
                    visible: Online.registered || Lan.enabled
                    icon: "devices"
                    iconSize: 18
                    active: Online.remoteId !== "" || Online.together.length > 0 || Online.leaderName !== ""
                    onClicked: devicesPopup.opened ? devicesPopup.close() : devicesPopup.open()
                    DevicesPopup {
                        id: devicesPopup
                        x: (devicesButton.width - width) / 2
                        y: -height - 18
                    }
                }
                IconButton {
                    // A radio of what plays: tracks like it follow, on and on.
                    icon: "radio"
                    iconSize: 18
                    enabled: root.remote ? root.rs.modern === true && !!root.rs.title : Player.hasTrack && !Online.inRoom
                    active: !root.remote && Player.queueContext.startsWith("radio:")
                    onClicked: root.remote ? Online.remoteCommand("radio") : Player.startRadio(Player.currentIndex)
                }
                IconButton {
                    icon: "share"
                    iconSize: 17
                    enabled: Player.hasTrack && !root.remote
                    onClicked: Online.shareCurrent()
                }
                IconButton {
                    icon: "equalizer"
                    iconSize: 18
                    active: Nav.page === "equalizer" || (Equalizer.enabled && Equalizer.preset !== "Flat")
                    onClicked: Nav.navigate("equalizer")
                }
                IconButton {
                    icon: "lyrics"
                    iconSize: 18
                    active: Nav.queueOpen && Nav.panelTab === "lyrics"
                    onClicked: {
                        if (Nav.queueOpen && Nav.panelTab === "lyrics") {
                            Nav.queueOpen = false
                        } else {
                            Nav.panelTab = "lyrics"
                            Nav.queueOpen = true
                        }
                    }
                }
                IconButton {
                    icon: "queue"
                    iconSize: 18
                    active: Nav.queueOpen && Nav.panelTab === "queue"
                    onClicked: {
                        if (Nav.queueOpen && Nav.panelTab === "queue") {
                            Nav.queueOpen = false
                        } else {
                            Nav.panelTab = "queue"
                            Nav.queueOpen = true
                        }
                    }
                }
                IconButton {
                    icon: "expand"
                    iconSize: 17
                    onClicked: Nav.immersive = true
                }
            }
        }

        IconButton {
            anchors.verticalCenter: parent.verticalCenter
            icon: root.shownMuted || root.shownVolume === 0 ? "volumeOff" : root.shownVolume < 0.5 ? "volumeDown" : "volumeUp"
            iconSize: 19
            showDot: false
            onClicked: root.remote ? Online.remoteCommand("mute", !root.shownMuted) : Player.muted = !Player.muted
        }
        ProgressSlider {
            anchors.verticalCenter: parent.verticalCenter
            width: 104
            value: root.shownMuted ? 0 : root.shownVolume
            labelFor: function(v) { return Math.round(v * 100) + "%" }
            onDragging: v => { if (!root.remote) { Player.muted = false; Player.volume = v } }
            onMoved: v => {
                if (root.remote) {
                    if (root.shownMuted)
                        Online.remoteCommand("mute", false)
                    Online.remoteCommand("volume", v)
                } else {
                    Player.muted = false
                    Player.volume = v
                }
            }
        }
    }
}
