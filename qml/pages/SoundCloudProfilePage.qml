import QtQuick
import QtQuick.Effects
import QtQuick.Layouts
import Everplay

// A SoundCloud profile (on SoundCloud artists are users): photo, description, links, and tabs with its tracks,
// albums, playlists, likes, reposts and followed profiles. Opened from a SoundCloud track's artist or from search.
Item {
    id: page
    property var args: ({})
    readonly property string userId: args.userId || ""
    property bool descriptionOpen: false

    readonly property var sc: SoundCloud.profilesRevision >= 0 && userId !== "" ? SoundCloud.profile(userId) : ({})
    readonly property string displayName: sc.name || args.name || ""
    readonly property bool loading: sc.loading === true

    // The tab is kept in the history entry, so Back returns to it.
    property string tab: args.tab || "overview"
    // What each tab is made of: a part with tracks, one with cards (SoundCloud.loadProfilePart).
    readonly property var tabParts: ({
        overview: ["popular", "tracks", "albums", "playlists", "related"], tracks: ["tracks"], albums: ["albums"],
        playlists: ["playlists"], likes: ["likes", "likedPlaylists"], reposts: ["reposts"], following: ["following"]
    })
    readonly property var tabNames: ({
        overview: qsTr("Overview"), tracks: qsTr("Tracks"), albums: qsTr("Albums"), playlists: qsTr("Playlists"),
        likes: qsTr("Likes"), reposts: qsTr("Reposts"), following: qsTr("Following")
    })
    // Text, not an array: it changes only when a tab comes or goes, so the tabs aren't rebuilt with every answer.
    readonly property string tabKeys: {
        const shown = { overview: true, tracks: sc.trackCount > 0, albums: (sc.albums || []).length > 0,
                        playlists: (sc.playlists || []).length > 0, likes: sc.likesCount > 0,
                        reposts: sc.loading === false && !sc.error, following: sc.followingCount > 0 }
        return Object.keys(shown).filter(key => shown[key] || key === tab).join(",")
    }
    readonly property var tabs: tabKeys.split(",")

    // The big buttons play what the tab shows (the most played tracks where it shows none).
    readonly property string playPart: tab === "tracks" || tab === "likes" || tab === "reposts" ? tab
                                     : sc.popularLoaded && rowsOf("popular").length === 0 ? "tracks" : "popular"
    readonly property var playRows: rowsOf(playPart)
    readonly property bool playingHere: Player.playing && playRows.indexOf(Player.currentIndex) >= 0

    function rowsOf(part) {
        if (Library.tracks.revision < 0 || SoundCloud.profilesRevision < 0)   // never: re-run when they change
            return []
        return Library.soundCloudProfileRows(userId, part)
    }
    function show(key) {
        tab = key
        load()
        if (Nav.page === "scprofile")
            Nav.remember(Object.assign({}, Nav.args, { tab: key }))
    }
    function load() { tabParts[tab].forEach(part => SoundCloud.loadProfilePart(userId, part)) }

    Component.onCompleted: {
        SoundCloud.loadProfile(userId)
        load()
        // Whether there are albums and playlists decides about their tabs.
        for (const part of ["albums", "playlists"])
            SoundCloud.loadProfilePart(userId, part)
    }

    // Loading, an error, or that there is nothing — under a part's title.
    component PartState: RowLayout {
        id: state
        required property string part
        required property bool empty
        readonly property string error: page.sc[part + "Error"] || ""
        readonly property bool busy: page.sc[part + "Busy"] === true
        visible: busy || error !== "" || empty
        spacing: 10
        Spinner { visible: state.busy; size: 18; color: Theme.textDim }
        Text {
            Layout.fillWidth: true
            visible: !state.busy
            text: state.error !== "" ? qsTr("Couldn't load the profile from SoundCloud: %1").arg(state.error) : qsTr("Nothing here yet")
            color: Theme.textDim
            font.pixelSize: 13
            wrapMode: Text.WordWrap
        }
        PillButton {
            visible: state.error !== ""
            kind: "ghost"
            text: qsTr("Try again")
            onClicked: SoundCloud.loadProfilePart(page.userId, state.part, true)
        }
    }

    // A part's tracks: "limit" of them with a way to the rest (moreTab), or all, a page at a time.
    component TrackList: ColumnLayout {
        id: list
        required property string part
        property string title: ""
        property string subtitle: ""
        property int limit: 0
        property string moreTab: ""
        property bool quiet: false   // without the empty state
        property int shown: limit > 0 ? limit : 50
        readonly property var rows: page.rowsOf(part)
        readonly property bool loaded: page.sc[part + "Loaded"] === true
        visible: rows.length > 0 || !quiet || !!page.sc[part + "Error"]
        Layout.fillWidth: true
        spacing: 6
        SectionHeader {
            visible: list.title !== ""
            title: list.title
            subtitle: list.subtitle
            action: list.moreTab !== "" && list.rows.length > list.limit ? qsTr("Show all") : ""
            onActionClicked: page.show(list.moreTab)
        }
        Repeater {
            // A count, not the array: rows that are there stay when the next page comes.
            model: Math.min(list.rows.length, list.shown)
            TrackRow {
                required property int index
                Layout.fillWidth: true
                trackIndex: list.rows[index] ?? -1
                number: index + 1
                queue: list.rows
                context: "scu:" + page.userId + "/" + list.part
                revealDelay: Math.min(index % 50, 12) * 25
            }
        }
        PartState { part: list.part; empty: list.loaded && list.rows.length === 0; Layout.fillWidth: true }
        PillButton {
            readonly property bool more: page.sc[list.part + "More"] === true
            visible: list.moreTab === "" && page.sc[list.part + "Busy"] !== true && list.rows.length > 0
                     && (list.rows.length > list.shown || more)
            Layout.topMargin: 6
            kind: "ghost"
            icon: "expandMore"
            text: qsTr("Show more")
            onClicked: {
                list.shown += 50
                if (list.rows.length < list.shown && more)
                    SoundCloud.loadProfilePart(page.userId, list.part, true)
            }
        }
    }

    // A part's playlists, albums or profiles as cards: one row of them with a way to the rest, or all.
    component CardList: ColumnLayout {
        id: cards
        required property string part
        property string title: ""
        property bool people: false
        property bool oneRow: false
        property string moreTab: ""  // the tab with all of them ("" = the row opens up here)
        property bool quiet: false
        readonly property var entries: page.sc[part] || []
        readonly property int cardWidth: people ? 132 : 168
        readonly property int perRow: Math.max(1, Math.floor((width + 18) / (cardWidth + 18)))
        readonly property bool more: page.sc[part + "More"] === true
        visible: entries.length > 0 || !quiet || !!page.sc[part + "Error"]
        Layout.fillWidth: true
        spacing: 14
        SectionHeader {
            visible: cards.title !== ""
            title: cards.title
            action: cards.oneRow && cards.entries.length > cards.perRow ? qsTr("Show all") : ""
            onActionClicked: cards.moreTab !== "" ? page.show(cards.moreTab) : cards.oneRow = false
        }
        Flow {
            Layout.fillWidth: true
            spacing: 18
            Repeater {
                model: cards.oneRow ? Math.min(cards.entries.length, cards.perRow) : cards.entries.length
                AlbumCard {
                    required property int index
                    readonly property var entry: cards.entries[index] ?? ({})
                    width: cards.cardWidth
                    shadow: cards.people ? roundShadow : squareShadow
                    round: cards.people
                    title: (cards.people ? entry.name : entry.title) || ""
                    subtitle: cards.people ? entry.subtitle || qsTr("Profile")
                            : [entry.userId && entry.userId !== page.userId ? entry.subtitle : entry.year > 0 ? String(entry.year) : "",
                               qsTr("%n tracks", "", entry.count || 0)].filter(s => s !== "").join(" · ")
                    cover: (cards.people ? entry.photo : entry.cover) || ""
                    colorA: "#d9a27e"
                    colorB: "#5a3a28"
                    seed: index
                    revealDelay: Math.min(index % 50, 12) * 30
                    onClicked: cards.people ? Nav.openSoundCloudProfile(entry.id, entry.name, entry.photo) : Nav.openSoundCloudList(entry)
                    onPlayClicked: cards.people ? clicked() : Nav.playSoundCloudList(entry.id)
                }
            }
        }
        PartState {
            part: cards.part
            empty: !cards.quiet && page.sc[cards.part + "Loaded"] === true && cards.entries.length === 0
            Layout.fillWidth: true
        }
        PillButton {
            visible: !cards.oneRow && cards.more && page.sc[cards.part + "Busy"] !== true
            kind: "ghost"
            icon: "expandMore"
            text: qsTr("Show more")
            onClicked: SoundCloud.loadProfilePart(page.userId, cards.part, true)
        }
    }

    // Colored glow behind the header (with a slight parallax)
    Rectangle {
        width: parent.width
        height: 460
        readonly property real scrolled: flick.contentY
        y: -scrolled * 0.45
        opacity: Math.max(0, 1 - scrolled / 460)
        gradient: Gradient {
            GradientStop { position: 0; color: Theme.alpha("#ff7a3d", 0.30) }
            GradientStop { position: 1; color: Theme.alpha("#ff7a3d", 0) }
        }
    }

    CardShadow { id: squareShadow; size: 168 }
    CardShadow { id: roundShadow; size: 132; radius: 66 }

    PageFlick {
        id: flick
        anchors.fill: parent
        spacing: 30

        // ---- header ----
        Reveal {
            RowLayout {
                width: parent.width
                spacing: 30

                ArtCover {
                    Layout.preferredWidth: 210
                    Layout.preferredHeight: 210
                    radius: Theme.r(105)
                    colorA: "#d9a27e"
                    colorB: "#5a3a28"
                    seed: 0
                    source: page.sc.photo || page.args.photo || ""
                    decorated: false
                    layer.enabled: true
                    layer.effect: MultiEffect {
                        shadowEnabled: true
                        shadowBlur: 1.0
                        shadowOpacity: 0.6
                        shadowVerticalOffset: 18
                    }
                    Icon {
                        anchors.centerIn: parent
                        visible: !parent.hasPicture
                        name: "person"
                        size: 84
                        color: "#f4efe8"
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignBottom
                    spacing: 8

                    Text {
                        text: page.sc.verified ? qsTr("PROFILE · SOUNDCLOUD · VERIFIED") : qsTr("PROFILE · SOUNDCLOUD")
                        color: Theme.textDim
                        font.pixelSize: 12
                        font.weight: Font.Bold
                        font.letterSpacing: 2.4
                    }
                    Text {
                        Layout.fillWidth: true
                        text: page.displayName
                        color: Theme.text
                        font.family: Theme.fontDisplay
                        font.pixelSize: page.displayName.length > 18 ? 48 : 64
                        font.weight: Font.Bold
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        lineHeight: 0.95
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: [page.sc.fullName && page.sc.fullName !== page.displayName ? page.sc.fullName : "",
                               page.sc.place || "", page.sc.subtitle || ""].filter(s => s !== "").join("  ·  ")
                        color: Theme.textDim
                        font.pixelSize: 14
                        elide: Text.ElideRight
                    }
                }
            }
        }

        // ---- actions ----
        Reveal {
            delay: 60
            RowLayout {
                width: parent.width
                spacing: 12

                PlayFab {
                    size: 58
                    playing: page.playingHere
                    enabled: page.playRows.length > 0
                    prefetchRow: page.playRows.length > 0 ? page.playRows[0] : -1
                    onClicked: page.playingHere ? Player.toggle()
                                                : Player.playFrom(page.playRows, page.playRows[0], "scu:" + page.userId + "/" + page.playPart)
                }
                IconButton {
                    // The overview's shuffle takes the newest uploads, not only the most played.
                    readonly property string part: page.playPart === "popular" && page.rowsOf("tracks").length > 0 ? "tracks" : page.playPart
                    icon: "shuffle"
                    iconSize: 24
                    implicitWidth: 46; implicitHeight: 46
                    enabled: page.playRows.length > 0
                    onClicked: Player.playShuffled(page.rowsOf(part), "scu:" + page.userId + "/" + part)
                }
                IconButton {
                    visible: (page.sc.url || "") !== ""
                    icon: "link"
                    iconSize: 22
                    implicitWidth: 42; implicitHeight: 42
                    showDot: false
                    onClicked: Qt.openUrlExternally(page.sc.url)
                }
                Spinner {
                    visible: page.loading
                    size: 20
                    color: Theme.textDim
                }
                Text {
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: page.sc.error ? qsTr("Couldn't load the profile from SoundCloud: %1").arg(page.sc.error) : ""
                    color: Theme.textDim
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }
                Item { Layout.fillWidth: true }
            }
        }

        // ---- tabs (they scroll sideways in a narrow window) ----
        Flickable {
            Layout.fillWidth: true
            implicitHeight: tabBar.height
            contentWidth: tabBar.width
            interactive: contentWidth > width
            clip: true
            SegmentedTabs {
                id: tabBar
                width: implicitWidth
                model: page.tabs.map(key => page.tabNames[key])
                onActivated: index => page.show(page.tabs[index])
                Binding {
                    target: tabBar
                    property: "currentIndex"
                    value: page.tabs.indexOf(page.tab)
                }
            }
        }

        Loader {
            Layout.fillWidth: true
            sourceComponent: page.tab === "overview" ? overviewTab : page.tab === "likes" ? likesTab
                           : page.tab === "reposts" ? repostsTab : page.tab === "tracks" ? tracksTab : cardsTab
        }
    }

    Component {
        id: overviewTab
        ColumnLayout {
            spacing: 30

            // ---- description ----
            Reveal {
                delay: 90
                visible: (page.sc.description || "") !== ""
                ColumnLayout {
                    width: Math.min(parent.width, 860)
                    spacing: 6
                    Text {
                        id: description
                        Layout.fillWidth: true
                        text: page.sc.description || ""
                        color: Theme.textDim
                        font.pixelSize: 14
                        lineHeight: 1.2
                        wrapMode: Text.WordWrap
                        maximumLineCount: page.descriptionOpen ? 1000 : 3
                        elide: Text.ElideRight
                    }
                    Text {
                        visible: description.truncated || page.descriptionOpen
                        text: page.descriptionOpen ? qsTr("Show less") : qsTr("Show more")
                        color: moreMouse.containsMouse ? Theme.text : Theme.accent
                        font.pixelSize: 13
                        font.weight: Font.DemiBold
                        MouseArea {
                            id: moreMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: page.descriptionOpen = !page.descriptionOpen
                        }
                    }
                }
            }

            // ---- the owner's links ----
            Flow {
                visible: (page.sc.links || []).length > 0
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: page.sc.links || []
                    PillButton {
                        required property var modelData
                        kind: "ghost"
                        icon: "globe"
                        text: modelData.title
                        fontSize: 13
                        onClicked: Qt.openUrlExternally(modelData.url)
                    }
                }
            }

            TrackList { part: "popular"; title: qsTr("Popular"); limit: 10; quiet: page.sc.popularBusy !== true }
            CardList { part: "albums"; title: qsTr("Albums"); oneRow: true; moreTab: "albums"; quiet: true }
            CardList { part: "playlists"; title: qsTr("Playlists"); oneRow: true; moreTab: "playlists"; quiet: true }
            TrackList { part: "tracks"; title: qsTr("Tracks"); subtitle: qsTr("Newest first"); limit: 10; moreTab: "tracks" }
            CardList { part: "related"; title: qsTr("Similar artists"); people: true; oneRow: true; quiet: true }
        }
    }
    Component { id: tracksTab; TrackList { part: "tracks" } }
    Component {
        id: likesTab
        ColumnLayout {
            spacing: 30
            CardList { part: "likedPlaylists"; title: qsTr("Playlists"); oneRow: true; quiet: true }
            TrackList { part: "likes"; title: qsTr("Tracks") }
        }
    }
    Component {
        id: repostsTab
        ColumnLayout {
            spacing: 30
            CardList { part: "reposts"; title: qsTr("Playlists"); oneRow: true; quiet: true }
            TrackList { part: "reposts"; title: qsTr("Tracks"); quiet: (page.sc.reposts || []).length > 0 }
        }
    }
    Component {
        id: cardsTab
        CardList { part: page.tab; people: page.tab === "following" }
    }
}
