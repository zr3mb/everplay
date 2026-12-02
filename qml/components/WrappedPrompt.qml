import QtQuick
import QtQuick.Effects
import Everplay

// The notification that the year's recap is ready ("Your year in music"). It shows from 4 December (see
// ListeningHistory.wrappedYear) once the year has enough plays, and goes away for good when it's opened or
// closed — the recap stays one click away on the Stats page.
Item {
    id: root

    property int year: ListeningHistory.wrappedYear()
    property string seen: Prefs.stringValue("wrapped/seen", "")
    property bool dismissed: false
    readonly property bool pending: year > 0 && !dismissed && seen !== String(year)
    // Only worked out while the notification can still show — not on every play of the rest of the year.
    readonly property var recap: {
        if (ListeningHistory.revision < 0 || ListeningHistory.wrappedRevision < 0)
            return ({})
        return pending ? ListeningHistory.wrapped(year) : ({})
    }
    readonly property bool wanted: pending && (recap.plays || 0) >= 10 && !Nav.onboarding && Nav.page !== "wrapped"
    property bool shown: false

    function open() {
        dismissed = true
        shown = false
        Nav.navigate("wrapped", { year: year })
    }
    function dismiss() {
        dismissed = true
        shown = false
        Prefs.setValue("wrapped/seen", String(year))
        seen = String(year)
    }

    // A running app notices that the day came.
    Timer {
        interval: 3600000
        repeat: true
        running: true
        onTriggered: root.year = ListeningHistory.wrappedYear()
    }
    // The account's other devices' plays count too: fetch them once, a while after the start.
    Timer {
        interval: 8000
        running: root.pending
        onTriggered: Online.fetchWrapped(root.year)
    }
    // And show the notification once the start-up has settled.
    Timer {
        interval: 5000
        running: root.wanted && !root.shown
        onTriggered: root.shown = true
    }
    onWantedChanged: if (!wanted) shown = false

    anchors.top: parent.top
    anchors.topMargin: 64
    anchors.right: parent.right
    anchors.rightMargin: 24 + (shown ? 0 : -40)
    width: 360
    height: 92
    opacity: shown ? 1 : 0
    visible: opacity > 0.01
    Behavior on opacity { NumberAnimation { duration: Theme.ms(420) } }
    Behavior on anchors.rightMargin { NumberAnimation { duration: Theme.ms(620); easing.type: Easing.OutBack } }

    Rectangle {
        id: card
        anchors.fill: parent
        radius: Theme.radiusM
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: "#5b2bff" }
            GradientStop { position: 1; color: "#ff4f9a" }
        }
        scale: cardMouse.pressed ? 0.98 : 1
        Behavior on scale { NumberAnimation { duration: Theme.ms(200); easing.type: Easing.OutBack } }
        layer.enabled: root.visible   // the shadow's textures are released while it's hidden
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowBlur: 1.0
            shadowOpacity: 0.55
            shadowVerticalOffset: 8
        }

        MouseArea {
            id: cardMouse
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: root.open()
        }

        Rectangle {
            id: badge
            x: 18
            anchors.verticalCenter: parent.verticalCenter
            width: 52
            height: 52
            radius: 26
            color: Qt.rgba(1, 1, 1, 0.22)
            Icon { anchors.centerIn: parent; name: "sparkle"; size: 26; color: "white" }
            SequentialAnimation on scale {
                running: root.shown
                loops: Animation.Infinite
                NumberAnimation { to: 1.08; duration: 900; easing.type: Easing.InOutSine }
                NumberAnimation { to: 1.0; duration: 900; easing.type: Easing.InOutSine }
            }
        }

        Column {
            anchors.left: badge.right
            anchors.leftMargin: 16
            anchors.right: closeButton.left
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 3
            Text {
                width: parent.width
                text: qsTr("Your %1 in music is ready").arg(root.year)
                color: "white"
                font.pixelSize: 16
                font.weight: Font.Bold
                elide: Text.ElideRight
            }
            Text {
                width: parent.width
                text: qsTr("Click to see your year")
                color: Qt.rgba(1, 1, 1, 0.85)
                font.pixelSize: 13
                elide: Text.ElideRight
            }
        }

        Rectangle {
            id: closeButton
            anchors { top: parent.top; right: parent.right; margins: 8 }
            width: 28
            height: 28
            radius: 14
            color: Qt.rgba(0, 0, 0, closeMouse.containsMouse ? 0.35 : 0)
            Icon { anchors.centerIn: parent; name: "close"; size: 12; color: "white" }
            MouseArea {
                id: closeMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.dismiss()
            }
        }
    }
}
