import QtQuick
import QtQuick.Layouts
import Everplay

// The equalizer of the device played from here (Online.remote.eq), shown on the Equalizer page in place of
// this computer's: on / off, the presets, the preamp and the gain of each band. Changes go to that device at
// once (Online.remoteCommand); the bands' type, frequency and width are edited on the device itself.
Item {
    id: root
    readonly property var device: Online.remote
    readonly property var eq: device.eq || ({})
    readonly property var bands: eq.bands || []
    readonly property real range: 12   // dB either way on the sliders

    function fmtFreq(f) {
        if (f >= 1000) return (f / 1000).toFixed(f >= 10000 ? 1 : 2).replace(/\.?0+$/, "") + " kHz"
        return Math.round(f) + " Hz"
    }
    function fmtDb(d) { return (d > 0 ? "+" : "") + Number(d).toFixed(1) + " dB" }
    function toSlider(db) { return (Math.max(-range, Math.min(range, db)) + range) / (2 * range) }
    function fromSlider(v) { return Math.round((v * 2 - 1) * range * 10) / 10 }

    component Label: Text {
        color: Theme.textDim
        font.pixelSize: 12
        font.weight: Font.DemiBold
        font.letterSpacing: 0.6
    }

    PageFlick {
        anchors.fill: parent
        spacing: 24

        // ---- header ----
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
                    RowLayout {
                        spacing: 8
                        Icon { name: "devices"; size: 16; color: Theme.accent }
                        Text {
                            Layout.fillWidth: true
                            text: qsTr("On %1 — changes play there right away").arg(root.device.name || "")
                            color: Theme.textDim
                            font.pixelSize: 14
                            wrapMode: Text.WordWrap
                        }
                    }
                }
                Toggle {
                    checked: root.eq.enabled === true
                    onToggled: c => Online.remoteCommand("eqEnabled", c)
                }
            }
        }

        // ---- presets ----
        Reveal {
            delay: 40
            ColumnLayout {
                width: parent.width
                spacing: 10
                Label { text: qsTr("PRESETS") }
                Flow {
                    Layout.fillWidth: true
                    spacing: 8
                    Repeater {
                        model: Equalizer.presets
                        PillButton {
                            required property string modelData
                            implicitHeight: 34
                            fontSize: 13
                            text: Equalizer.presetLabel(modelData)
                            kind: root.eq.preset === modelData ? "primary" : "secondary"
                            onClicked: Online.remoteCommand("eqPreset", modelData)
                        }
                    }
                }
            }
        }

        // ---- preamp and bands ----
        Reveal {
            delay: 80
            ColumnLayout {
                width: parent.width
                spacing: 12
                opacity: root.eq.enabled === true ? 1 : 0.55

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 14
                    Label { Layout.preferredWidth: 90; text: qsTr("PREAMP") }
                    ProgressSlider {
                        Layout.fillWidth: true
                        value: root.toSlider(root.eq.preamp || 0)
                        labelFor: function(v) { return root.fmtDb(root.fromSlider(v)) }
                        onMoved: v => Online.remoteCommand("eqPreamp", root.fromSlider(v))
                    }
                    Text {
                        Layout.preferredWidth: 70
                        horizontalAlignment: Text.AlignRight
                        text: root.fmtDb(root.eq.preamp || 0)
                        color: Theme.text
                        font.pixelSize: 13
                        font.features: { "tnum": 1 }
                    }
                }

                Repeater {
                    model: root.bands
                    RowLayout {
                        id: bandRow
                        required property var modelData
                        required property int index
                        readonly property bool usesGain: [1, 2, 3].indexOf(modelData.type) >= 0
                        Layout.fillWidth: true
                        spacing: 14
                        opacity: usesGain && modelData.enabled !== false ? 1 : 0.4
                        Label { Layout.preferredWidth: 90; text: root.fmtFreq(bandRow.modelData.freq) }
                        ProgressSlider {
                            Layout.fillWidth: true
                            enabled: bandRow.usesGain
                            value: root.toSlider(bandRow.modelData.gain || 0)
                            labelFor: function(v) { return root.fmtDb(root.fromSlider(v)) }
                            onMoved: v => Online.remoteCommand("eqBand", root.fromSlider(v), bandRow.index)
                        }
                        Text {
                            Layout.preferredWidth: 70
                            horizontalAlignment: Text.AlignRight
                            text: bandRow.usesGain ? root.fmtDb(bandRow.modelData.gain || 0) : "—"
                            color: Theme.text
                            font.pixelSize: 13
                            font.features: { "tnum": 1 }
                        }
                    }
                }

                Text {
                    Layout.fillWidth: true
                    visible: root.bands.length === 0
                    text: qsTr("That device hasn't sent its equalizer yet — update Everplay there.")
                    color: Theme.textDim
                    font.pixelSize: 13
                    wrapMode: Text.WordWrap
                }
            }
        }
    }
}
