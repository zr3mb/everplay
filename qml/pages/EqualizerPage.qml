import QtQuick
import QtQuick.Layouts
import Everplay

// Parametric equalizer: a graph with band points, a preamp fader with a meter
// and limiter, an editor for the selected band and presets.
Item {
    id: page
    property var args: ({})
    property int selected: 3
    // This computer's equalizer, or another device's (Online.eqDevice) — the same page for both
    readonly property bool remote: Online.eqDevice !== ""
    readonly property var eq: remote ? Online.remoteEqualizer : Equalizer
    readonly property var device: Online.otherDevices.find(d => d.id === Online.eqDevice) || ({})

    readonly property var bandColors: ["#c98585", "#cdb388", "#a3bcab", "#8fb7b3", "#93a8c3", "#ab9fc3", "#cda2a6"]
    readonly property var typeNames: [qsTr("Low cut"), qsTr("Low shelf"), qsTr("Bell"), qsTr("High shelf"), qsTr("High cut"), qsTr("Notch"), qsTr("Band pass")]
    readonly property var band: page.eq.bands[selected]
    readonly property bool isCut: band.type === Equalizer.LowCut || band.type === Equalizer.HighCut

    function fmtFreq(f) {
        if (f >= 1000) return (f / 1000).toFixed(f >= 10000 ? 1 : 2).replace(/\.?0+$/, "") + " kHz"
        return Math.round(f) + " Hz"
    }
    function fmtDb(d) { return (d > 0 ? "+" : "") + d.toFixed(1) + " dB" }

    component Param: ColumnLayout {
        id: param
        property string label: ""
        property string valueText: ""
        property real value: 0
        property bool active: true
        property var bubble: null
        signal edited(real v)

        Layout.fillWidth: true
        Layout.preferredWidth: 100
        spacing: 8
        opacity: active ? 1 : 0.35

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: param.label
                color: Theme.textDim
                font.pixelSize: 12
                font.weight: Font.DemiBold
                font.letterSpacing: 0.6
            }
            Text {
                text: param.valueText
                color: Theme.text
                font.pixelSize: 13
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
            }
        }
        ProgressSlider {
            Layout.fillWidth: true
            enabled: param.active
            value: param.value
            activeColor: page.bandColors[page.selected]
            labelFor: param.bubble
            onDragging: v => param.edited(v)
            onMoved: v => param.edited(v)
        }
    }

    PageFlick {
        anchors.fill: parent
        spacing: 26

        // ---- header -----------------------------------------------------------------
        Reveal {
            RowLayout {
                width: parent.width
                spacing: 16

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Equalizer")
                        color: Theme.text
                        font.family: Theme.fontDisplay
                        font.pixelSize: 38
                        font.weight: Font.Bold
                    }
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Drag the points · the mouse wheel changes the width · double-click resets · right-click turns a band off")
                        color: Theme.textDim
                        font.pixelSize: 14
                        elide: Text.ElideRight
                    }
                }
                Text {
                    text: page.eq.enabled ? qsTr("On", "equalizer") : qsTr("Off", "equalizer")
                    color: page.eq.enabled ? Theme.text : Theme.textDim
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                }
                Toggle {
                    checked: page.eq.enabled
                    onToggled: c => page.eq.enabled = c
                }
            }
        }

        // ---- whose equalizer -----------------------------------------------------------
        Reveal {
            visible: Online.otherDevices.length > 0
            delay: 30
            ColumnLayout {
                width: parent.width
                spacing: 10
                Flow {
                    Layout.fillWidth: true
                    spacing: 8
                    Repeater {
                        // through a string: the list changes with everything the devices do, the buttons only with it
                        readonly property string names: JSON.stringify([{ id: "", name: qsTr("This computer") }]
                                                            .concat(Online.otherDevices.map(d => ({ id: d.id, name: d.name }))))
                        model: JSON.parse(names)
                        PillButton {
                            required property var modelData
                            implicitHeight: 34
                            fontSize: 13
                            icon: modelData.id === "" ? "music" : "devices"
                            text: modelData.name
                            kind: modelData.id === Online.eqDevice ? "primary" : "secondary"
                            onClicked: Online.eqDevice = modelData.id
                        }
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: page.remote
                    text: page.device.modern ? qsTr("On %1 — changes play there right away").arg(page.device.name || "")
                                             : qsTr("Update Everplay on %1 to change its equalizer from here.").arg(page.device.name || "")
                    color: page.device.modern ? Theme.textDim : Theme.warning
                    font.pixelSize: 13
                    wrapMode: Text.WordWrap
                }
            }
        }

        // ---- presets ------------------------------------------------------------------
        Reveal {
            delay: 50
            Flow {
                width: parent.width
                spacing: 8

                Repeater {
                    model: page.eq.presets
                    Rectangle {
                        id: chip
                        required property var modelData
                        readonly property bool current: page.eq.preset === modelData
                        width: chipText.implicitWidth + 30
                        height: 34
                        radius: 17
                        color: current ? Theme.selection : Theme.alpha(Theme.text, chipMouse.containsMouse ? 0.11 : 0.06)
                        Behavior on color { ColorAnimation { duration: Theme.normal } }
                        Text {
                            id: chipText
                            anchors.centerIn: parent
                            text: Language.effective !== "" ? page.eq.presetLabel(chip.modelData) : ""   // re-evaluated when the language changes
                            color: chip.current ? Theme.onSelection : Theme.textDim
                            font.pixelSize: 13
                            font.weight: chip.current ? Font.DemiBold : Font.Medium
                        }
                        MouseArea {
                            id: chipMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: page.eq.applyPreset(chip.modelData)
                        }
                    }
                }
                Text {
                    visible: page.eq.preset === "Custom"
                    height: 34
                    verticalAlignment: Text.AlignVCenter
                    leftPadding: 6
                    text: qsTr("Custom settings")
                    color: Theme.accent
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                }
            }
        }

        // ---- graph + master ------------------------------------------------------------
        Reveal {
            delay: 100
            RowLayout {
                width: parent.width
                spacing: 16

                EqGraph {
                    eq: page.eq
                    Layout.fillWidth: true
                    Layout.preferredHeight: 380
                    colors: page.bandColors
                    selected: page.selected
                    onSelectRequested: i => page.selected = i
                }

                // Master: preamp, output meter, limiter
                Rectangle {
                    Layout.preferredWidth: 150
                    Layout.preferredHeight: 380
                    radius: Theme.r(20)
                    color: Qt.rgba(0, 0, 0, 0.22)
                    border.width: 1
                    border.color: Qt.rgba(1, 1, 1, 0.06)

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 10

                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: "MASTER"
                            color: Theme.textFaint
                            font.pixelSize: 11
                            font.weight: Font.Bold
                            font.letterSpacing: 2
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 12

                            Fader {
                                Layout.fillHeight: true
                                Layout.preferredWidth: 46
                                from: -page.eq.maxPreamp
                                to: page.eq.maxPreamp
                                value: page.eq.preamp
                                onMoved: v => page.eq.preamp = v
                            }

                            // Meter: level after EQ (before the limiter), scale -48 … +12 dBFS
                            Item {
                                id: meter
                                visible: !page.remote
                                Layout.fillHeight: true
                                Layout.preferredWidth: 12
                                readonly property real lo: -48
                                readonly property real hi: 12
                                function yOf(db) { return (1 - (Math.max(lo, Math.min(hi, db)) - lo) / (hi - lo)) * height }

                                Rectangle {
                                    anchors.fill: parent
                                    radius: Theme.r(4)
                                    color: Qt.rgba(1, 1, 1, 0.06)
                                }
                                Rectangle {
                                    anchors.bottom: parent.bottom
                                    width: parent.width
                                    height: parent.height - meter.yOf(page.eq.peak)
                                    radius: Theme.r(4)
                                    gradient: Gradient {
                                        GradientStop { position: 0.0; color: Theme.danger }
                                        GradientStop { position: 0.2; color: Theme.warning }
                                        GradientStop { position: 0.45; color: Theme.success }
                                        GradientStop { position: 1.0; color: Theme.alpha(Theme.success, 0.5) }
                                    }
                                }
                                // 0 dBFS
                                Rectangle {
                                    y: meter.yOf(0)
                                    x: -3
                                    width: parent.width + 6
                                    height: 1
                                    color: Qt.rgba(1, 1, 1, 0.5)
                                }
                            }

                            // Reduction by the limiter (grows downwards)
                            Item {
                                Layout.fillHeight: true
                                Layout.preferredWidth: 6
                                visible: page.eq.limiter && !page.remote
                                Rectangle {
                                    anchors.fill: parent
                                    radius: Theme.r(3)
                                    color: Qt.rgba(1, 1, 1, 0.04)
                                }
                                Rectangle {
                                    width: parent.width
                                    radius: Theme.r(3)
                                    height: Math.min(1, page.eq.reduction / 24) * parent.height
                                    color: Theme.warning
                                }
                            }
                        }

                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: page.fmtDb(page.eq.preamp)
                            color: Theme.text
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            font.features: { "tnum": 1 }
                        }

                        Rectangle {
                            visible: !page.remote
                            Layout.fillWidth: true
                            implicitHeight: 24
                            radius: 12
                            color: page.eq.clipping ? Theme.alpha(Theme.danger, 0.85)
                                 : page.eq.limiter && page.eq.reduction > 0.5 ? Theme.alpha(Theme.warning, 0.25)
                                 : Qt.rgba(1, 1, 1, 0.05)
                            Behavior on color { ColorAnimation { duration: Theme.ms(120) } }
                            Text {
                                anchors.centerIn: parent
                                text: page.eq.clipping ? qsTr("CLIPPING")
                                    : page.eq.limiter && page.eq.reduction > 0.5 ? qsTr("LIMIT −%1 dB").arg(page.eq.reduction.toFixed(1))
                                    : "OK"
                                color: page.eq.clipping ? "#ffffff" : Theme.textDim
                                font.pixelSize: 10
                                font.weight: Font.Bold
                                font.letterSpacing: 0.8
                            }
                        }

                        RowLayout {
                            Layout.alignment: Qt.AlignHCenter
                            spacing: 8
                            Text {
                                text: "Limiter"
                                color: Theme.textDim
                                font.pixelSize: 12
                            }
                            Toggle {
                                checked: page.eq.limiter
                                onToggled: c => page.eq.limiter = c
                            }
                        }
                    }
                }
            }
        }

        // ---- band editor ------------------------------------------------------------------
        Reveal {
            delay: 150
            Rectangle {
                width: parent.width
                implicitHeight: editor.implicitHeight + 44
                radius: Theme.r(20)
                color: Qt.rgba(0, 0, 0, 0.18)
                border.width: 1
                border.color: Theme.alpha(page.bandColors[page.selected], 0.25)
                Behavior on border.color { ColorAnimation { duration: Theme.normal } }

                ColumnLayout {
                    id: editor
                    x: 22
                    y: 22
                    width: parent.width - 44
                    spacing: 20

                    // Band choice
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Repeater {
                            model: 7
                            Rectangle {
                                id: bandChip
                                required property int index
                                readonly property bool sel: index === page.selected
                                readonly property var info: page.eq.bands[index]
                                Layout.preferredWidth: 44
                                Layout.preferredHeight: 34
                                radius: Theme.r(12)
                                color: sel ? page.bandColors[index] : Theme.alpha(page.bandColors[index], bandMouse.containsMouse ? 0.22 : 0.12)
                                opacity: info.enabled ? 1 : 0.45
                                Behavior on color { ColorAnimation { duration: Theme.fast } }
                                Text {
                                    anchors.centerIn: parent
                                    text: bandChip.index + 1
                                    color: bandChip.sel ? "#15161a" : page.bandColors[bandChip.index]
                                    font.pixelSize: 14
                                    font.weight: Font.Bold
                                }
                                MouseArea {
                                    id: bandMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: page.selected = bandChip.index
                                }
                            }
                        }

                        Item { Layout.fillWidth: true }

                        Text {
                            text: page.band.enabled ? qsTr("Band active") : qsTr("Band off")
                            color: Theme.textDim
                            font.pixelSize: 13
                        }
                        Toggle {
                            checked: page.band.enabled
                            onToggled: c => page.eq.setBandEnabled(page.selected, c)
                        }
                        PillButton {
                            kind: "ghost"
                            icon: "refresh"
                            text: qsTr("Reset")
                            onClicked: page.eq.resetBand(page.selected)
                        }
                    }

                    // Filter type
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8
                        Repeater {
                            model: page.typeNames
                            Rectangle {
                                id: typeChip
                                required property var modelData
                                required property int index
                                readonly property bool current: page.band.type === index
                                width: typeText.implicitWidth + 28
                                height: 32
                                radius: 16
                                color: current ? Theme.alpha(page.bandColors[page.selected], 0.9)
                                               : Theme.alpha(Theme.text, typeMouse.containsMouse ? 0.1 : 0.05)
                                Behavior on color { ColorAnimation { duration: Theme.fast } }
                                Text {
                                    id: typeText
                                    anchors.centerIn: parent
                                    text: typeChip.modelData
                                    color: typeChip.current ? "#15161a" : Theme.textDim
                                    font.pixelSize: 12
                                    font.weight: typeChip.current ? Font.DemiBold : Font.Medium
                                }
                                MouseArea {
                                    id: typeMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: page.eq.setBandType(page.selected, typeChip.index)
                                }
                            }
                        }
                    }

                    // Parameters
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 28

                        Param {
                            label: qsTr("FREQUENCY")
                            valueText: page.fmtFreq(page.band.freq)
                            value: Math.log(page.band.freq / 20) / Math.log(1000)
                            bubble: function(v) { return page.fmtFreq(20 * Math.pow(1000, v)) }
                            onEdited: v => page.eq.setBandFreq(page.selected, 20 * Math.pow(1000, v))
                        }
                        Param {
                            label: qsTr("GAIN")
                            active: page.band.usesGain
                            valueText: page.band.usesGain ? page.fmtDb(page.band.gain) : "—"
                            value: (page.band.gain + page.eq.maxGain) / (2 * page.eq.maxGain)
                            bubble: function(v) { return page.fmtDb((v * 2 - 1) * page.eq.maxGain) }
                            onEdited: v => page.eq.setBandGain(page.selected, Math.round((v * 2 - 1) * page.eq.maxGain * 10) / 10)
                        }
                        Param {
                            label: page.isCut ? qsTr("RESONANCE (Q)") : qsTr("WIDTH (Q)")
                            valueText: page.band.q.toFixed(2)
                            value: Math.log(page.band.q / 0.1) / Math.log(180)
                            bubble: function(v) { return "Q " + (0.1 * Math.pow(180, v)).toFixed(2) }
                            onEdited: v => page.eq.setBandQ(page.selected, 0.1 * Math.pow(180, v))
                        }
                    }

                    // Slope for cut filters
                    RowLayout {
                        visible: page.isCut
                        spacing: 12
                        Text {
                            text: qsTr("SLOPE")
                            color: Theme.textDim
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                            font.letterSpacing: 0.6
                        }
                        SegmentedTabs {
                            model: [12, 24, 48].map(n => qsTr("%1 dB/oct.").arg(n))
                            currentIndex: page.band.slope >= 4 ? 2 : page.band.slope >= 2 ? 1 : 0
                            onActivated: i => page.eq.setBandSlope(page.selected, [1, 2, 4][i])
                        }
                    }
                }
            }
        }
    }
}
