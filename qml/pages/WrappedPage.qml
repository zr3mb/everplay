import QtQuick
import QtQuick.Layouts
import Everplay

// Your year in music: a story of full-colour slides built from the year's plays (ListeningHistory.wrapped) —
// what was heard on this device and on every other device signed in to the same Everplay account.
// Click, → / ← or the arrows move through it; Esc closes it.
FocusScope {
    id: page
    property var args: ({})
    readonly property int year: (args && args.year) ? args.year : (ListeningHistory.wrappedYear() || new Date().getFullYear())
    readonly property var d: {
        // Never true: the reads make the page follow the plays that arrive from the account.
        if (ListeningHistory.revision < 0 || ListeningHistory.wrappedRevision < 0 || Library.genresRevision < 0)
            return ({})
        return ListeningHistory.wrapped(year)
    }
    readonly property bool empty: (d.plays || 0) === 0
    readonly property var topArtist: (d.topArtists || [])[0] || ({})
    readonly property var topTrack: (d.topTracks || [])[0] || ({})
    readonly property var topGenre: (d.topGenres || [])[0] || ({})

    readonly property var slides: {
        if (empty)
            return ["empty"]
        const s = ["intro", "minutes", "artist"]
        if ((d.topArtists || []).length > 1)
            s.push("artists")
        s.push("track")
        if ((d.topTracks || []).length > 1)
            s.push("tracks")
        if ((d.topGenres || []).length > 0)
            s.push("genres")
        s.push("daypart", "months", "streak")
        if ((d.devices || 1) > 1)
            s.push("devices")
        s.push("outro")
        return s
    }
    property int current: (args && args.slide) ? args.slide : 0
    readonly property int slideIndex: Math.max(0, Math.min(current, slides.length - 1))

    readonly property var palettes: ({
        intro: ["#5b2bff", "#ff4f9a"], minutes: ["#0b8f6a", "#0a3d62"], artist: ["#ff7a18", "#b3126b"],
        artists: ["#8e2de2", "#3a1c9e"], track: ["#f857a6", "#c0392b"], tracks: ["#11998e", "#1d4e89"],
        genres: ["#e8431a", "#7a1fa2"], daypart: ["#1b2a49", "#3d6a9e"], months: ["#00a58e", "#2b5876"],
        streak: ["#f7971e", "#d81b60"], devices: ["#4776e6", "#8e54e9"], outro: ["#1fae57", "#124d2c"],
        empty: ["#34344a", "#1b1b27"]
    })
    readonly property var monthNames: [qsTr("January"), qsTr("February"), qsTr("March"), qsTr("April"), qsTr("May"),
                                       qsTr("June"), qsTr("July"), qsTr("August"), qsTr("September"),
                                       qsTr("October"), qsTr("November"), qsTr("December")]

    function next() { if (current < slides.length - 1) ++current }
    function prev() { if (current > 0) --current }
    function close() { if (Nav.canGoBack) Nav.back(); else Nav.navigate("home") }
    function duration(minutes) {
        return minutes >= 120 ? qsTr("%1 h").arg(Math.round(minutes / 60)) : qsTr("%1 min").arg(minutes)
    }

    focus: true
    Keys.onRightPressed: next()
    Keys.onLeftPressed: prev()
    Keys.onEscapePressed: close()

    Component.onCompleted: {
        forceActiveFocus()
        Prefs.setValue("wrapped/seen", String(year))
        Online.fetchWrapped(year)   // the other devices' plays join (nothing happens without an account)
    }

    // ---- building blocks -------------------------------------------------------------

    component Kicker: Text {
        Layout.fillWidth: true
        color: Qt.rgba(1, 1, 1, 0.8)
        font.pixelSize: 14
        font.weight: Font.DemiBold
        font.letterSpacing: 2
        font.capitalization: Font.AllUppercase
        wrapMode: Text.WordWrap
    }

    component Headline: Text {
        Layout.fillWidth: true
        color: "white"
        font.family: Theme.fontDisplay
        font.pixelSize: 54
        font.weight: Font.Black
        wrapMode: Text.WordWrap
        lineHeight: 0.95
    }

    component Sub: Text {
        Layout.fillWidth: true
        color: Qt.rgba(1, 1, 1, 0.84)
        font.pixelSize: 19
        wrapMode: Text.WordWrap
    }

    // The number counts up while its slide is on screen.
    component BigNumber: Text {
        id: big
        property real target: 0
        property bool go: false
        property real counted: go ? target : 0
        Behavior on counted { NumberAnimation { duration: 1500; easing.type: Easing.OutCubic } }
        Layout.fillWidth: true
        text: Number(Math.round(counted)).toLocaleString(Qt.locale(), "f", 0)
        color: "white"
        font.family: Theme.fontDisplay
        font.pixelSize: 128
        font.weight: Font.Black
        font.features: { "tnum": 1 }
    }

    // A slide's content: centred, rising into place when its slide appears.
    component SlideBase: Item {
        id: base
        property bool shown: false
        property real lift: shown ? 0 : 40
        Behavior on lift { NumberAnimation { duration: 800; easing.type: Easing.OutQuint } }
        default property alias content: column.data

        ColumnLayout {
            id: column
            anchors.centerIn: parent
            width: Math.min(parent.width - 96, 760)
            spacing: 14
            opacity: base.shown ? 1 : 0
            transform: Translate { y: base.lift }
            Behavior on opacity { NumberAnimation { duration: 600 } }
        }
    }

    component RankRow: RowLayout {
        id: rr
        property int rank: 1
        property string title: ""
        property string subtitle: ""
        property string cover: ""
        property bool round: false
        Layout.fillWidth: true
        spacing: 16
        Text {
            Layout.preferredWidth: 34
            horizontalAlignment: Text.AlignRight
            text: rr.rank
            color: Qt.rgba(1, 1, 1, 0.6)
            font.pixelSize: 26
            font.weight: Font.Bold
        }
        ArtCover {
            Layout.preferredWidth: 56
            Layout.preferredHeight: 56
            radius: rr.round ? 28 : Theme.r(10)
            seed: rr.rank
            colorA: Theme.accent
            colorB: Theme.accent2
            decorated: false
            source: rr.cover
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Text {
                Layout.fillWidth: true
                text: rr.title
                color: "white"
                font.pixelSize: 21
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Text {
                Layout.fillWidth: true
                text: rr.subtitle
                color: Qt.rgba(1, 1, 1, 0.72)
                font.pixelSize: 14
                elide: Text.ElideRight
            }
        }
    }

    component BarChart: Item {
        id: chart
        property var values: []
        property var labels: []
        property int highlight: -1
        property bool go: false
        readonly property real peak: Math.max(1, ...values)
        Layout.fillWidth: true
        Layout.topMargin: 10
        implicitHeight: 184

        Row {
            id: bars
            width: parent.width
            height: 150
            spacing: 4
            Repeater {
                model: chart.values
                Item {
                    required property var modelData
                    required property int index
                    width: (bars.width - (chart.values.length - 1) * bars.spacing) / Math.max(1, chart.values.length)
                    height: bars.height
                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: chart.go ? Math.max(4, parent.height * modelData / chart.peak) : 4
                        radius: Math.min(6, width / 2)
                        color: index === chart.highlight ? "white" : Qt.rgba(1, 1, 1, 0.38)
                        Behavior on height { NumberAnimation { duration: 900 + index * 30; easing.type: Easing.OutCubic } }
                    }
                }
            }
        }
        Row {
            y: 160
            width: parent.width
            Repeater {
                model: chart.labels
                Text {
                    required property var modelData
                    width: parent.width / Math.max(1, chart.labels.length)
                    horizontalAlignment: Text.AlignHCenter
                    text: modelData
                    color: Qt.rgba(1, 1, 1, 0.7)
                    font.pixelSize: 12
                }
            }
        }
    }

    // ---- the slides ------------------------------------------------------------------

    Component {
        id: emptySlide
        SlideBase {
            id: s
            Headline { text: qsTr("Not enough listening yet") }
            Sub {
                text: qsTr("Your year in music appears once you've played some tracks in %1. A track counts after 30 seconds of listening.").arg(page.year)
            }
            PillButton {
                Layout.topMargin: 18
                text: qsTr("Back")
                onClicked: page.close()
            }
        }
    }

    Component {
        id: introSlide
        SlideBase {
            Kicker { text: qsTr("Everplay · %1").arg(page.year) }
            Headline { text: qsTr("Your year in music"); font.pixelSize: 80 }
            Sub {
                Layout.topMargin: 12
                text: qsTr("Everything you played in %1, put together from all your devices.").arg(page.year)
            }
            Sub {
                Layout.topMargin: 26
                opacity: 0.7
                font.pixelSize: 15
                text: qsTr("Click or press → to continue")
            }
        }
    }

    Component {
        id: minutesSlide
        SlideBase {
            id: s
            Kicker { text: qsTr("This year you listened for") }
            BigNumber { target: page.d.minutes || 0; go: s.shown }
            Headline { text: qsTr("minutes of music"); font.pixelSize: 40 }
            Sub {
                Layout.topMargin: 12
                text: qsTr("That's about %n hours", "", Math.round((page.d.minutes || 0) / 60))
            }
            Sub {
                text: qsTr("%n plays", "", page.d.plays || 0) + " · " + qsTr("%n days with music", "", page.d.days || 0)
            }
        }
    }

    Component {
        id: artistSlide
        SlideBase {
            Kicker { text: qsTr("Your top artist") }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 8
                spacing: 34
                ArtCover {
                    Layout.preferredWidth: 200
                    Layout.preferredHeight: 200
                    radius: 100
                    seed: 3
                    colorA: Theme.accent
                    colorB: Theme.accent2
                    decorated: false
                    source: page.topArtist.cover || ""
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Headline { text: page.topArtist.name || ""; font.pixelSize: 58 }
                    Sub {
                        text: qsTr("%1% of everything you listened to").arg(page.d.topArtistShare || 0)
                    }
                    Sub {
                        text: qsTr("%n plays", "", page.topArtist.plays || 0) + " · " + page.duration(page.topArtist.minutes || 0)
                    }
                }
            }
        }
    }

    Component {
        id: artistsSlide
        SlideBase {
            Kicker { text: qsTr("Your top artists") }
            Repeater {
                model: page.d.topArtists || []
                RankRow {
                    required property var modelData
                    required property int index
                    rank: index + 1
                    round: true
                    title: modelData.name
                    subtitle: qsTr("%n plays", "", modelData.plays) + " · " + page.duration(modelData.minutes)
                    cover: modelData.cover || ""
                }
            }
        }
    }

    Component {
        id: trackSlide
        SlideBase {
            Kicker { text: qsTr("Your top track") }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 8
                spacing: 34
                ArtCover {
                    Layout.preferredWidth: 200
                    Layout.preferredHeight: 200
                    radius: Theme.r(18)
                    seed: 5
                    colorA: Theme.accent
                    colorB: Theme.accent2
                    source: page.topTrack.cover || ""
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Headline { text: page.topTrack.title || ""; font.pixelSize: 48 }
                    Sub { text: page.topTrack.artist || "" }
                    Sub { text: qsTr("Played %n times", "", page.topTrack.plays || 0) }
                }
            }
        }
    }

    Component {
        id: tracksSlide
        SlideBase {
            Kicker { text: qsTr("Your top tracks") }
            Repeater {
                model: page.d.topTracks || []
                RankRow {
                    required property var modelData
                    required property int index
                    rank: index + 1
                    title: modelData.title
                    subtitle: modelData.artist + " · " + qsTr("%n plays", "", modelData.plays)
                    cover: modelData.cover || ""
                }
            }
        }
    }

    Component {
        id: genresSlide
        SlideBase {
            id: s
            Kicker { text: qsTr("Your sound") }
            Headline { text: page.topGenre.name || ""; font.pixelSize: 68 }
            Sub { text: qsTr("%1% of your plays").arg(Math.round((page.topGenre.share || 0) * 100)) }
            Repeater {
                model: (page.d.topGenres || []).slice(1)
                ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    spacing: 5
                    RowLayout {
                        Layout.fillWidth: true
                        Text { Layout.fillWidth: true; text: modelData.name; color: "white"; font.pixelSize: 16 }
                        Text { text: Math.round(modelData.share * 100) + "%"; color: Qt.rgba(1, 1, 1, 0.75); font.pixelSize: 14 }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        height: 6
                        radius: 3
                        color: Qt.rgba(1, 1, 1, 0.22)
                        Rectangle {
                            width: s.shown ? parent.width * modelData.share : 0
                            height: parent.height
                            radius: 3
                            color: "white"
                            Behavior on width { NumberAnimation { duration: 1000; easing.type: Easing.OutCubic } }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: daypartSlide
        SlideBase {
            id: s
            Kicker { text: qsTr("When you listen") }
            Headline {
                font.pixelSize: 64
                text: page.d.daypart === "night" ? qsTr("Night owl")
                      : page.d.daypart === "morning" ? qsTr("Early bird")
                      : page.d.daypart === "evening" ? qsTr("Evening listener") : qsTr("Daytime listener")
            }
            Sub { text: qsTr("Your music peaks around %1:00.").arg(page.d.peakHour || 0) }
            BarChart {
                values: page.d.byHour || []
                highlight: page.d.peakHour || 0
                go: s.shown
                labels: ["0:00", "", "", "", "", "", "6:00", "", "", "", "", "", "12:00", "", "", "", "", "", "18:00", "", "", "", "", ""]
            }
        }
    }

    Component {
        id: monthsSlide
        SlideBase {
            id: s
            Kicker { text: qsTr("Month by month") }
            Headline {
                font.pixelSize: 46
                text: qsTr("%1 was your biggest month").arg(page.monthNames[page.d.busiestMonth || 0])
            }
            BarChart {
                values: page.d.byMonth || []
                highlight: page.d.busiestMonth || 0
                go: s.shown
                labels: page.monthNames.map(m => m.slice(0, 3))
            }
        }
    }

    Component {
        id: streakSlide
        SlideBase {
            id: s
            Kicker { text: qsTr("Your longest streak") }
            BigNumber { target: page.d.streak || 0; go: s.shown }
            Headline { text: qsTr("days in a row"); font.pixelSize: 40 }
            Sub {
                Layout.topMargin: 12
                visible: page.d.busiestDay !== undefined && page.d.busiestDay !== null
                text: visible ? qsTr("Your busiest day was %1 — %2 of music")
                                  .arg(page.d.busiestDay.toLocaleDateString(Qt.locale(Language.effective), "d MMMM"))
                                  .arg(page.duration(page.d.busiestDayMinutes || 0))
                              : ""
            }
        }
    }

    Component {
        id: devicesSlide
        SlideBase {
            Kicker { text: qsTr("One account, %n devices", "", page.d.devices || 1) }
            Headline { text: qsTr("All your listening, together"); font.pixelSize: 56 }
            Sub {
                Layout.topMargin: 12
                text: qsTr("Plays from every device signed in to your Everplay account are counted in this story.")
            }
        }
    }

    Component {
        id: outroSlide
        SlideBase {
            Kicker { text: qsTr("That's your %1").arg(page.year) }
            Headline { text: qsTr("Thanks for listening"); font.pixelSize: 64 }
            Sub {
                Layout.topMargin: 12
                text: qsTr("%1 of music · %2").arg(page.duration(page.d.minutes || 0)).arg(qsTr("%n plays", "", page.d.plays || 0))
            }
            Sub { text: qsTr("Top artist: %1").arg(page.topArtist.name || "—") }
            Sub { text: qsTr("Top track: %1").arg(page.topTrack.title || "—") }
            Sub { visible: !!page.topGenre.name; text: qsTr("Top genre: %1").arg(page.topGenre.name || "") }
            RowLayout {
                Layout.topMargin: 22
                spacing: 12
                PillButton { text: qsTr("Watch again"); icon: "refresh"; onClicked: page.current = 0 }
                PillButton { text: qsTr("Open your stats"); kind: "secondary"; onClicked: Nav.navigate("stats") }
            }
        }
    }

    function slideComponent(id) {
        switch (id) {
        case "intro": return introSlide
        case "minutes": return minutesSlide
        case "artist": return artistSlide
        case "artists": return artistsSlide
        case "track": return trackSlide
        case "tracks": return tracksSlide
        case "genres": return genresSlide
        case "daypart": return daypartSlide
        case "months": return monthsSlide
        case "streak": return streakSlide
        case "devices": return devicesSlide
        case "outro": return outroSlide
        default: return emptySlide
        }
    }

    // ---- the stage -------------------------------------------------------------------

    // Click the left third to go back, anywhere else to go on.
    MouseArea {
        anchors.fill: parent
        onClicked: mouse => mouse.x < width * 0.3 ? page.prev() : page.next()
    }

    Repeater {
        model: page.slides
        Item {
            id: slide
            required property string modelData
            required property int index
            readonly property bool active: index === page.slideIndex
            anchors.fill: parent
            opacity: active ? 1 : 0
            visible: opacity > 0.01
            enabled: active
            Behavior on opacity { NumberAnimation { duration: Theme.ms(420) } }

            Rectangle {
                anchors.fill: parent
                radius: Theme.radiusL
                gradient: Gradient {
                    GradientStop { position: 0; color: (page.palettes[slide.modelData] || page.palettes.intro)[0] }
                    GradientStop { position: 1; color: (page.palettes[slide.modelData] || page.palettes.intro)[1] }
                }
            }
            // The slide is built, then its content rises into place (and its numbers count up) a moment later.
            Loader {
                id: loader
                anchors.fill: parent
                active: slide.visible
                sourceComponent: page.slideComponent(slide.modelData)
                onLoaded: reveal.restart()
            }
            Timer {
                id: reveal
                interval: 60
                onTriggered: if (loader.item && slide.active) loader.item.shown = true
            }
            Connections {
                target: slide
                function onActiveChanged() {
                    if (slide.active)
                        reveal.restart()
                    else if (loader.item)
                        loader.item.shown = false
                }
            }
        }
    }

    // Progress, and the way out
    Row {
        id: segments
        anchors { top: parent.top; left: parent.left; right: closeButton.left; margins: 22; rightMargin: 14 }
        spacing: 5
        visible: page.slides.length > 1
        Repeater {
            model: page.slides.length
            Item {
                required property int index
                width: (segments.width - (page.slides.length - 1) * segments.spacing) / page.slides.length
                height: 14
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width
                    height: 4
                    radius: 2
                    color: index <= page.slideIndex ? "white" : Qt.rgba(1, 1, 1, 0.3)
                    Behavior on color { ColorAnimation { duration: Theme.ms(300) } }
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: page.current = index
                }
            }
        }
    }

    Rectangle {
        id: closeButton
        anchors { top: parent.top; right: parent.right; margins: 16 }
        width: 36
        height: 36
        radius: 18
        color: Qt.rgba(0, 0, 0, closeMouse.containsMouse ? 0.42 : 0.26)
        Icon { anchors.centerIn: parent; name: "close"; size: 16; color: "white" }
        MouseArea {
            id: closeMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: page.close()
        }
    }

    // The other devices' plays are on their way
    Row {
        anchors { bottom: parent.bottom; left: parent.left; margins: 22 }
        spacing: 8
        visible: ListeningHistory.wrappedSyncing
        Spinner { anchors.verticalCenter: parent.verticalCenter; size: 16; color: "white" }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Adding your other devices…")
            color: Qt.rgba(1, 1, 1, 0.8)
            font.pixelSize: 13
        }
    }

    Repeater {
        model: [{ side: "left", icon: "chevronLeft" }, { side: "right", icon: "chevronRight" }]
        Rectangle {
            id: arrow
            required property var modelData
            readonly property bool isLeft: modelData.side === "left"
            anchors.verticalCenter: parent.verticalCenter
            x: isLeft ? 18 : parent.width - width - 18
            width: 42
            height: 42
            radius: 21
            visible: page.slides.length > 1 && (isLeft ? page.slideIndex > 0 : page.slideIndex < page.slides.length - 1)
            color: Qt.rgba(0, 0, 0, arrowMouse.containsMouse ? 0.42 : 0.22)
            Icon { anchors.centerIn: parent; name: arrow.modelData.icon; size: 20; color: "white" }
            MouseArea {
                id: arrowMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: arrow.isLeft ? page.prev() : page.next()
            }
        }
    }
}
