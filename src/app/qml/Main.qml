// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore
import QtQuick.Dialogs
import ShDigi 1.0

ApplicationWindow {
    id: window
    width: 1180
    height: 760
    readonly property bool tabletWindow: Qt.platform.os === "ios"
    minimumWidth: tabletWindow ? 0 : 680
    minimumHeight: tabletWindow ? 0 : 520
    visibility: tabletWindow ? Window.FullScreen : Window.AutomaticVisibility
    visible: true
    title: "shDigital — " + (appController.stationStore.activeProfile.name || "Radio")
    color: "#11161d"

    palette.window: "#11161d"
    palette.windowText: "#e7edf5"
    palette.base: "#171e27"
    palette.alternateBase: "#1d2631"
    palette.text: "#e7edf5"
    palette.placeholderText: "#8492a2"
    palette.button: "#263241"
    palette.buttonText: "#e7edf5"
    palette.highlight: "#247fa3"
    palette.highlightedText: "white"

    Settings {
        id: highlightSettings
        objectName: "highlightRules"
        category: "DecodeHighlighting"
        property bool enabled: true
        property string watchCalls: ""
        property string needed: ""
        property string activities: "CQ POTA, CQ SOTA"
    }
    Settings {
        id: aidSettings
        objectName: "operatingAidSettings"
        category: "OperatingAids"
        property bool miles: false
        property bool alertNewDxcc: false
        property bool alertNewGrid: false
        property bool alertWatched: false
    }
    function formatDistance(km) {
        if (km < 0) return ""
        return aidSettings.miles ? Math.round(km * 0.621371) + " mi" : km + " km"
    }
    Connections {
        target: appController
        function onDecodeReceived(text, newCall, newDxcc, newGrid) {
            if ((aidSettings.alertNewDxcc && newDxcc) || (aidSettings.alertNewGrid && newGrid)
                    || (aidSettings.alertWatched && highlightSettings.watchCalls.length > 0
                        && window.matchesRule(text, highlightSettings.watchCalls)))
                appController.playAlert()
        }
    }
    Settings {
        id: waterfallSettings
        category: "Waterfall"
        property real mainGain: 0.0
        property real subGain: 0.0
        property real mainContrast: 1.0
        property real subContrast: 1.0
    }
    Settings {
        id: spectrumSettings
        category: "RadioSpectrum"
        property bool show: true
        property real mainZoom: 1.0
        property real subZoom: 1.0
    }
    property real receiverFraction: 0.5
    function saveCurrentLayout() {
        appController.saveLayout({ x: x, y: y, width: width, height: height,
            maximized: visibility === Window.Maximized, subEnabled: appController.subEnabled,
            receiverFraction: receiverSplit.width > 0 && appController.subEnabled && receiverSplit.orientation === Qt.Horizontal
                              ? mainPane.width / receiverSplit.width : receiverFraction })
    }
    function restoreProfile() {
        const layout = appController.profileLayout
        if (!tabletWindow) {
            if (layout.width > 0) width = Math.max(minimumWidth, Math.min(layout.width, Screen.desktopAvailableWidth))
            if (layout.height > 0) height = Math.max(minimumHeight, Math.min(layout.height, Screen.desktopAvailableHeight))
            if (layout.x !== undefined) x = Math.max(Screen.virtualX, Math.min(layout.x, Screen.virtualX + Screen.desktopAvailableWidth - width))
            if (layout.y !== undefined) y = Math.max(Screen.virtualY, Math.min(layout.y, Screen.virtualY + Screen.desktopAvailableHeight - height))
        }
        receiverFraction = Math.max(0.2, Math.min(0.8, layout.receiverFraction || 0.5))
        if (mainModeHolder.control) mainModeHolder.control.currentIndex = window.decodeModeIndex(appController.savedMainMode)
        if (subModeHolder.control) subModeHolder.control.currentIndex = window.decodeModeIndex(appController.savedSubMode)
        Qt.callLater(function() { mainPane.SplitView.preferredWidth = receiverSplit.width * receiverFraction })
        if (!tabletWindow) {
            if (layout.maximized) showMaximized()
            else if (visibility === Window.Maximized) showNormal()
        }
    }
    Component.onCompleted: restoreProfile()
    onClosing: saveCurrentLayout()
    property double utcNow: Date.now()
    readonly property var ft8Frequencies: [
        { label: "160m  1.840", mhz: "1.840" },
        { label: "80m  3.573", mhz: "3.573" },
        { label: "60m  5.357", mhz: "5.357" },
        { label: "40m  7.074", mhz: "7.074" },
        { label: "30m  10.136", mhz: "10.136" },
        { label: "20m  14.074", mhz: "14.074" },
        { label: "17m  18.100", mhz: "18.100" },
        { label: "15m  21.074", mhz: "21.074" },
        { label: "12m  24.915", mhz: "24.915" },
        { label: "10m  28.074", mhz: "28.074" },
        { label: "6m  50.313", mhz: "50.313" },
        { label: "2m  144.174", mhz: "144.174" }
    ]
    readonly property var decodeModes: ["FT8", "FT4", "FT2", "CW", "RTTY"]
    // Common RTTY activity frequencies (dial, USB / DATA).
    readonly property var rttyFrequencies: [
        { label: "80m  3.580", mhz: "3.580" },
        { label: "40m  7.040", mhz: "7.040" },
        { label: "30m  10.140", mhz: "10.140" },
        { label: "20m  14.085", mhz: "14.085" },
        { label: "17m  18.100", mhz: "18.100" },
        { label: "15m  21.085", mhz: "21.085" },
        { label: "12m  24.920", mhz: "24.920" },
        { label: "10m  28.085", mhz: "28.085" }
    ]
    function decodeModeIndex(mode) { return Math.max(0, decodeModes.indexOf(mode)) }
    // Common CW QRP/activity frequencies.
    readonly property var cwFrequencies: [
        { label: "160m  1.810", mhz: "1.810" },
        { label: "80m  3.560", mhz: "3.560" },
        { label: "40m  7.030", mhz: "7.030" },
        { label: "30m  10.106", mhz: "10.106" },
        { label: "20m  14.060", mhz: "14.060" },
        { label: "17m  18.086", mhz: "18.086" },
        { label: "15m  21.060", mhz: "21.060" },
        { label: "12m  24.906", mhz: "24.906" },
        { label: "10m  28.060", mhz: "28.060" },
        { label: "6m  50.090", mhz: "50.090" }
    ]
    // Decoder text brightness by confidence: lower cost is better.
    function cwTextColor(cost) {
        if (cost <= -2) return "#ff8a8f"  // our own transmitted text
        if (cost < 0) return "#e6edf3"
        if (cost < 0.25) return "#f1f5f9"
        if (cost < 0.5) return "#c7d3df"
        if (cost < 0.75) return "#8f9cac"
        return "#66727f"
    }
    // Callsigns in CW/RTTY text: kind 3 is your call, 2 is listed in Super
    // Check Partial, 1 only looks like a call. Dimmer when the decoder was
    // less sure of the letters, like the text itself.
    function callsignStyle(kind, confidence) {
        const level = confidence > 0.75 ? 0 : confidence > 0.5 ? 1 : 2
        const colors = kind === 3 ? ["#ff6b9a", "#d95c84", "#a4506c"]
                     : kind === 2 ? ["#5fe3ff", "#4bb5cc", "#3f8797"]
                                  : ["#ffd166", "#cfaa55", "#977e44"]
        return "color:" + colors[level] + (kind >= 2 ? ";font-weight:bold" : ";text-decoration:underline")
    }
    function htmlEscape(text) {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }
    // FT2 dial frequencies follow Decodium's defaults.
    readonly property var ft2Frequencies: [
        { label: "160m  1.843", mhz: "1.843" },
        { label: "80m  3.578", mhz: "3.578" },
        { label: "60m  5.360", mhz: "5.360" },
        { label: "40m  7.062", mhz: "7.062" },
        { label: "30m  10.144", mhz: "10.144" },
        { label: "20m  14.084", mhz: "14.084" },
        { label: "17m  18.108", mhz: "18.108" },
        { label: "15m  21.144", mhz: "21.144" },
        { label: "12m  24.923", mhz: "24.923" },
        { label: "10m  28.184", mhz: "28.184" },
        { label: "6m  50.316", mhz: "50.316" },
        { label: "2m  144.177", mhz: "144.177" }
    ]
    readonly property var ft4Frequencies: [
        { label: "160m  1.840", mhz: "1.840" },
        { label: "80m  3.575", mhz: "3.575" },
        { label: "40m  7.0475", mhz: "7.0475" },
        { label: "30m  10.140", mhz: "10.140" },
        { label: "20m  14.080", mhz: "14.080" },
        { label: "17m  18.104", mhz: "18.104" },
        { label: "15m  21.140", mhz: "21.140" },
        { label: "12m  24.919", mhz: "24.919" },
        { label: "10m  28.180", mhz: "28.180" },
        { label: "6m  50.318", mhz: "50.318" },
        { label: "2m  144.170", mhz: "144.170" }
    ]
    Timer { interval: 100; running: true; repeat: true; onTriggered: window.utcNow = Date.now() }
    function matchesRule(message, rules) {
        const words = " " + message.toUpperCase().replace(/[<>]/g, "").trim().replace(/\s+/g, " ") + " "
        return rules.toUpperCase().split(/[,;\n]+/).some(function(rule) {
            const clean = rule.trim().replace(/\s+/g, " ")
            return clean.length > 0 && words.indexOf(" " + clean + " ") >= 0
        })
    }
    function waterfallFrequency(x, width) {
        if (width <= 0) return 0
        return Math.max(0, Math.min(3000, Math.round(x * 3000 / width)))
    }
    // Color GridTracker/JTAlert asked for (HighlightCallsign), if any.
    function remoteHighlight(message) {
        const marks = appController.wsjtHighlights
        if (!marks) return ""
        const words = message.toUpperCase().split(/\s+/)
        for (let i = 0; i < words.length; ++i) {
            const color = marks[words[i].replace(/[<>]/g, "")]
            if (color) return color
        }
        return ""
    }

    function highlightColor(message) {
        const remote = remoteHighlight(message)
        if (remote.length) return remote
        if (!highlightSettings.enabled) return ""
        if (matchesRule(message, appController.stationCallsign)) return "#613342"
        if (appController.decodeSelected && matchesRule(message, appController.selectedTarget)) return "#244c68"
        if (matchesRule(message, highlightSettings.watchCalls)) return "#574279"
        if (matchesRule(message, highlightSettings.needed)) return "#305c42"
        if (matchesRule(message, highlightSettings.activities)) return "#68542c"
        return ""
    }

    Dialog {
        id: ic705CalibrationDialog
        objectName: "ic705CalibrationDialog"
        title: appController.ic705LevelTestAvailable ? "Test IC-705 transmit level" : "Test transmit level"
        modal: true
        anchors.centerIn: parent
        width: Math.min(460, window.width - 40)
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: ic705AlcCeiling.currentIndex = Math.max(0, [10, 15, 20, 25].indexOf(appController.ic705AlcLimit))
        onAccepted: appController.ic705LevelTestAvailable
                    ? appController.startIC705Calibration([10, 15, 20, 25][ic705AlcCeiling.currentIndex], ic705AutoFind.checked)
                    : appController.startTxLevelTest(ic705AutoFind.checked)
        ColumnLayout {
            width: parent.width
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: "This transmits a test tone for up to 12 seconds on the current frequency. "
                      + "Use a dummy load or a clear frequency. Choose RF power on the radio"
                      + (appController.ic705LevelTestAvailable ? " (50% = 5 W). " : ". ")
                      + "Automatic search raises the audio in " + (appController.ic705LevelTestAvailable ? "1%" : "3% (1% near full power)")
                      + " steps, then backs off and checks the lowest level where power stops rising. It saves that level and the actual power reached. Manual testing holds a constant 1500 Hz tone and lets you adjust TX audio. HALT TX stops the test."
                      + (appController.ic705LevelTestAvailable ? "" : " Leave the FTX-1 MOD gain fixed; if ALC trips first, lower MOD gain and run it again.")
            }
            CheckBox { id: ic705AutoFind; text: "Find power plateau automatically"; checked: true }
            Label { text: "ALC ceiling (% of app meter reference)"; visible: appController.ic705LevelTestAvailable }
            ComboBox {
                visible: appController.ic705LevelTestAvailable
                id: ic705AlcCeiling
                objectName: "ic705AlcCeiling"
                model: ["10%", "15%", "20%", "25%"]
                Layout.fillWidth: true
            }
            Label {
                visible: appController.ic705LevelTestAvailable
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: "These are app meter limits, not Icom recommendations or RF power percentages. "
                      + "The selected ceiling and calibrated audio level are saved with this radio and used for normal TX."
            }
        }
    }

    Dialog {
        id: frequencyDialog
        objectName: "frequencyDialog"
        property bool mainReceiver: true
        function openFor(main, currentFrequency) {
            mainReceiver = main
            frequencyEntry.text = currentFrequency.replace(" MHz", "")
            open()
            frequencyEntry.forceActiveFocus()
            frequencyEntry.selectAll()
        }
        title: "Set " + (mainReceiver ? "Main / VFO A" : "Sub / VFO B") + " frequency"
        modal: true
        anchors.centerIn: parent
        width: Math.min(400, window.width - 40)
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: appController.tuneReceiver(mainReceiver, frequencyEntry.text)
        ColumnLayout {
            width: parent.width
            Label { text: "Dial frequency (MHz or Hz)" }
            TextField {
                id: frequencyEntry
                Layout.fillWidth: true
                placeholderText: "14.074"
                inputMethodHints: Qt.ImhFormattedNumbersOnly
                onAccepted: frequencyDialog.accept()
            }
            Label {
                text: "Examples: 14.074 MHz or 14074000 Hz"
                color: "#8f9cac"
                font.pixelSize: 11
            }
        }
    }

    Dialog {
        id: highlightDialog
        title: "Decode highlighting"
        modal: true
        anchors.centerIn: parent
        width: Math.min(480, window.width - 40)
        standardButtons: Dialog.Save | Dialog.Cancel
        onOpened: {
            highlightEnabled.checked = highlightSettings.enabled
            watchCalls.text = highlightSettings.watchCalls
            neededEntries.text = highlightSettings.needed
            activityEntries.text = highlightSettings.activities
        }
        onAccepted: {
            highlightSettings.enabled = highlightEnabled.checked
            highlightSettings.watchCalls = watchCalls.text
            highlightSettings.needed = neededEntries.text
            highlightSettings.activities = activityEntries.text
        }
        ColumnLayout {
            width: parent.width
            CheckBox { id: highlightEnabled; text: "Highlight both decode windows" }
            Label { text: "Priority: my call (rose), contact (blue), watch (purple),\nneeded (green), activity (gold). Selection has a cyan border."; wrapMode: Text.Wrap; Layout.fillWidth: true }
            Label { text: "Watch callsigns, separated by commas" }
            TextField { id: watchCalls; Layout.fillWidth: true; placeholderText: "K1ABC, W1AW" }
            Label { text: "Needed callsigns or grids (manual list)" }
            TextField { id: neededEntries; Layout.fillWidth: true; placeholderText: "9J2FI, EM13" }
            Label { text: "Activity phrases, separated by commas" }
            TextField { id: activityEntries; Layout.fillWidth: true; placeholderText: "CQ POTA, CQ SOTA, CQ FD" }
            Label { text: "Matches complete words/phrases. Rules apply to existing and new decodes. Gold rows: new DXCC on band/mode. Green rows: new callsign on band/mode. Strikethrough: worked today (UTC). Custom highlights take priority."; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }

    Dialog {
        id: benchConfirmDialog
        modal: true
        anchors.centerIn: parent
        title: "Confirm no-RF K4 bench test"
        standardButtons: Dialog.Ok | Dialog.Cancel
        width: Math.min(520, window.width - 40)
        onAccepted: appController.confirmBenchTest()
        onRejected: appController.haltTx()
        contentItem: Label {
            text: "The K4 has reported TEST mode and 0 W. TEST mode prevents RF output, but downstream amplifiers or accessories may still be keyed. Confirm that all external keyed equipment is off or disconnected and nobody is working on it."
            wrapMode: Text.WordWrap
            color: "#e7edf5"
        }
    }

    Connections {
        target: appController
        function onBenchConfirmationRequested() {
            benchConfirmDialog.open()
        }
    }

    component CwPanel: ColumnLayout {
        id: cwPanel
        required property var cw
        required property string receiverName
        // CW is sent on VFO A, so only the Main pane has the transmit controls.
        property bool transmitControls: false
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: cwToolbar.implicitHeight + 6
            color: "#131a22"
            RowLayout {
                id: cwToolbar
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 6
                spacing: 6
                Label { text: "Decoder"; color: "#8f9cac"; font.pixelSize: 11 }
                ComboBox {
                    objectName: "cwDecoder"
                    model: cwPanel.cw.decoderLabels
                    currentIndex: cwPanel.cw.decoderKeys.indexOf(cwPanel.cw.decoder)
                    implicitContentWidthPolicy: ComboBox.WidestText
                    onActivated: function(index) { cwPanel.cw.decoder = cwPanel.cw.decoderKeys[index] }
                    ToolTip.visible: hovered
                    ToolTip.text: "ggmorse is a classic DSP decoder with pitch and speed control. DeepFist and DeepCW are neural decoders; their models download on first use."
                }
                Button {
                    text: "Pitch " + (cwPanel.cw.pitch > 0 ? cwPanel.cw.pitch.toFixed(0) + " Hz" : "—")
                    visible: cwPanel.cw.supportsTuning
                    checkable: true
                    checked: cwPanel.cw.pitchLocked
                    enabled: cwPanel.cw.pitchLocked || cwPanel.cw.pitch > 0
                    onToggled: cwPanel.cw.pitchLocked = checked
                    ToolTip.visible: hovered
                    ToolTip.text: "Lock the decoder to the current pitch"
                }
                Button {
                    text: "Speed " + (cwPanel.cw.speed > 0 ? cwPanel.cw.speed.toFixed(0) + " WPM" : "—")
                    visible: cwPanel.cw.supportsTuning
                    checkable: true
                    checked: cwPanel.cw.speedLocked
                    enabled: cwPanel.cw.speedLocked || cwPanel.cw.speed > 0
                    onToggled: cwPanel.cw.speedLocked = checked
                    ToolTip.visible: hovered
                    ToolTip.text: "Lock the decoder to the current speed"
                }
                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: Math.min(implicitWidth, 120)
                    text: cwPanel.cw.status
                    color: cwPanel.cw.canRetry ? "#ef6b73" : "#8f9cac"
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    ToolTip.visible: statusHover.hovered && truncated
                    ToolTip.text: cwPanel.cw.status
                    HoverHandler { id: statusHover }
                }
                Button { text: "Retry"; visible: cwPanel.cw.canRetry; onClicked: cwPanel.cw.retry() }
                ToolButton {
                    text: "⧉"
                    enabled: cwView.length > 0
                    onClicked: cwView.copyAll()
                    ToolTip.visible: hovered
                    ToolTip.text: "Copy all decoded text"
                }
                ToolButton {
                    text: "✕"
                    onClicked: cwPanel.cw.clearText()
                    ToolTip.visible: hovered
                    ToolTip.text: "Clear decoded text"
                }
            }
        }

        DecodedTextView {
            id: cwView
            objectName: "cwText"
            Layout.fillWidth: true
            Layout.fillHeight: true
            receiver: cwPanel.cw
            listeningText: "Listening for CW on " + cwPanel.receiverName + "…"
            onWordPicked: function(word) { appController.keyboard.captureCall(word) }
        }

        KeyboardQsoBar { mode: "CW"; Layout.fillWidth: true }
        MacroBar { mode: "CW"; visible: cwPanel.transmitControls; Layout.fillWidth: true }
        KeyboardSendBar { mode: "CW"; visible: cwPanel.transmitControls; Layout.fillWidth: true }

        Repeater {
            // F1-F8 send the CW macros; Esc stops. Active while this panel shows.
            model: cwPanel.transmitControls && cwPanel.visible ? 8 : 0
            delegate: Item {
                required property int index
                Shortcut {
                    sequence: "F" + (index + 1)
                    context: Qt.ApplicationShortcut
                    onActivated: appController.sendCwMacro(index)
                }
            }
        }
        Shortcut {
            sequence: "Esc"
            enabled: cwPanel.transmitControls && cwPanel.visible && appController.cwTransmitting
            context: Qt.ApplicationShortcut
            onActivated: appController.stopCw()
        }
    }

    // The contact being worked in a keyboard mode, and logging it.
    component KeyboardQsoBar: Rectangle {
        id: qsoBar
        required property string mode
        readonly property var keyboard: appController.keyboard
        implicitHeight: qsoFlow.implicitHeight + 8
        color: "#131a22"
        Flow {
            id: qsoFlow
            x: 6
            y: 4
            width: parent.width - 12
            spacing: 6
            TextField {
                objectName: "keyboardCall"
                width: 104
                placeholderText: "Call"
                text: qsoBar.keyboard.call
                font.family: fixedFontFamily
                font.capitalization: Font.AllUppercase
                onTextEdited: qsoBar.keyboard.call = text
                ToolTip.visible: hovered
                ToolTip.text: "Their call ({CALL}). Double-click a call in the decoded text to fill it in."
            }
            TextField {
                width: 80
                placeholderText: "Name"
                text: qsoBar.keyboard.name
                onTextEdited: qsoBar.keyboard.name = text
                ToolTip.visible: hovered
                ToolTip.text: "Their name ({NAME})"
            }
            TextField {
                width: 52
                placeholderText: "Sent"
                text: qsoBar.keyboard.reportSent
                onTextEdited: qsoBar.keyboard.reportSent = text
                ToolTip.visible: hovered
                ToolTip.text: "Report sent ({RST})"
            }
            TextField {
                width: 52
                placeholderText: "Rcvd"
                text: qsoBar.keyboard.reportReceived
                onTextEdited: qsoBar.keyboard.reportReceived = text
                ToolTip.visible: hovered
                ToolTip.text: "Report received ({RSTR})"
            }
            TextField {
                width: 64
                placeholderText: "Exch"
                text: qsoBar.keyboard.exchange
                onTextEdited: qsoBar.keyboard.exchange = text
                ToolTip.visible: hovered
                ToolTip.text: "Exchange received ({EXCH}): a number is logged as SRX"
            }
            Row {
                spacing: 2
                Label { text: "Nr"; color: "#8f9cac"; font.pixelSize: 11; anchors.verticalCenter: parent.verticalCenter }
                SpinBox {
                    objectName: "keyboardSerial"
                    width: 92
                    from: 1; to: 99999
                    editable: true
                    value: qsoBar.keyboard.serial
                    onValueModified: qsoBar.keyboard.serial = value
                    ToolTip.visible: hovered
                    ToolTip.text: "Next serial number ({NR}, {CUTNR}); goes up by one when a QSO is logged"
                }
                ToolButton {
                    text: "↺"
                    onClicked: qsoBar.keyboard.resetSerial()
                    ToolTip.visible: hovered
                    ToolTip.text: "Reset the serial number to 001"
                }
            }
            Button {
                objectName: "keyboardLog"
                text: "Log"
                enabled: qsoBar.keyboard.call.length >= 3
                onClicked: appController.logKeyboardQso(qsoBar.mode)
                ToolTip.visible: hovered
                ToolTip.text: "Log this " + qsoBar.mode + " QSO, then clear the contact and advance the serial number"
            }
            ToolButton {
                text: "✕"
                onClicked: qsoBar.keyboard.clearQso()
                ToolTip.visible: hovered
                ToolTip.text: "Clear the contact without logging"
            }
        }
    }

    // F1-F8 macro buttons for one keyboard mode.
    component MacroBar: Rectangle {
        id: macroBar
        required property string mode
        readonly property bool canSend: (mode === "CW" ? appController.cwTransmitStatus
                                                       : appController.rttyTransmitStatus).length === 0
        readonly property var macros: mode === "CW" ? appController.keyboard.cwMacros : appController.keyboard.rttyMacros
        implicitHeight: macroFlow.implicitHeight + 8
        color: "#131a22"
        Flow {
            id: macroFlow
            x: 6
            y: 4
            width: parent.width - 12
            spacing: 4
            Repeater {
                model: macroBar.macros
                delegate: Button {
                    required property int index
                    required property var modelData
                    objectName: macroBar.mode.toLowerCase() + "Macro" + (index + 1)
                    width: 92
                    text: "F" + (index + 1) + " " + (modelData.label || "—")
                    enabled: macroBar.canSend && modelData.text.length > 0
                    onClicked: macroBar.mode === "CW" ? appController.sendCwMacro(index)
                                                      : appController.sendRttyMacro(index)
                    ToolTip.visible: hovered
                    ToolTip.text: modelData.text || "Empty: use Edit to define it"
                }
            }
            Button {
                text: "Edit…"
                onClicked: macroEditor.openFor(macroBar.mode)
            }
        }
    }

    // Type-ahead, CW speed, stop, and why sending is not possible right now.
    component KeyboardSendBar: Rectangle {
        id: sendBar
        required property string mode
        readonly property bool cw: mode === "CW"
        readonly property string status: cw ? appController.cwTransmitStatus : appController.rttyTransmitStatus
        readonly property bool sending: cw ? appController.cwTransmitting : appController.rttyTransmitting
        readonly property string prefix: mode.toLowerCase()
        implicitHeight: sendColumn.implicitHeight + 8
        color: "#131a22"
        ColumnLayout {
            id: sendColumn
            x: 6
            y: 4
            width: parent.width - 12
            spacing: 4
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                TextField {
                    id: typeAhead
                    objectName: sendBar.prefix + "TypeAhead"
                    Layout.fillWidth: true
                    placeholderText: sendBar.cw
                        ? "Type CW and press Enter to send  ·  <AR> <SK> <BT> <KN> for prosigns"
                        : "Type RTTY and press Enter to send"
                    font.family: fixedFontFamily
                    font.capitalization: Font.AllUppercase
                    enabled: sendBar.status.length === 0
                    onAccepted: if (sendBar.cw ? appController.sendCwText(text) : appController.sendRttyText(text)) clear()
                }
                SpinBox {
                    objectName: "cwSpeed"
                    visible: sendBar.cw
                    from: 5; to: 60
                    editable: true
                    value: appController.keyboard.cwSpeed
                    onValueModified: appController.keyboard.cwSpeed = value
                    textFromValue: function(value) { return value + " WPM" }
                    valueFromText: function(text) { return parseInt(text) }
                    ToolTip.visible: hovered
                    ToolTip.text: "Keyer speed for text sent from here"
                }
                Button {
                    objectName: sendBar.prefix + "Stop"
                    text: "Stop"
                    enabled: sendBar.sending
                    onClicked: sendBar.cw ? appController.stopCw() : appController.stopRtty()
                    palette.button: sendBar.sending ? "#a23c43" : "#2a3440"
                    ToolTip.visible: hovered
                    ToolTip.text: "Stop sending (Esc). HALT TX also stops " + sendBar.mode + "."
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: sendBar.status.length > 0 || sendBar.sending
                Label {
                    Layout.fillWidth: true
                    text: sendBar.sending ? "Sending…" : sendBar.status
                    color: sendBar.sending ? "#ff8a8f" : "#ffd166"
                    font.pixelSize: 11
                    wrapMode: Text.Wrap
                }
                Button {
                    objectName: sendBar.cw ? "setRadioCw" : "setRadioRtty"
                    text: sendBar.cw ? "Set radio to CW" : "Set radio to " + appController.rttyRadioModeLabel
                    visible: appController.connected && (sendBar.cw
                        ? appController.cwKeyerAvailable && !appController.radioInCwMode
                        : appController.rttyTransmitAvailable && !appController.radioInRttyTxMode)
                    onClicked: sendBar.cw ? appController.setRadioCwMode() : appController.setRadioRttyMode()
                }
            }
        }
    }

    // Running decoded text, coloured by confidence. Shared by CW and RTTY.
    component DecodedTextView: ScrollView {
        id: textView
        required property var receiver
        required property string listeningText
        signal wordPicked(string word)
        readonly property int length: area.length
        function copyAll() { area.selectAll(); area.copy(); area.deselect() }
        function html(text) {
            return window.htmlEscape(text).replace(/\n/g, "<br>")
        }
        // The word being received: where it starts in the text and how sure
        // the decoder was of its letters. Finished words that read as
        // callsigns are re-styled in place.
        property int wordStart: -1
        property string word: ""
        property real wordCost: 0
        property int wordCostCount: 0
        property bool wordTransmitted: false
        function span(text, color) {
            return "<span style=\"white-space:pre-wrap;color:" + color + "\">" + html(text) + "</span>"
        }
        function finishWord() {
            if (wordStart < 0) return
            const start = wordStart
            const text = word
            wordStart = -1
            if (wordTransmitted || text.length < 3) return
            const kind = appController.callsignClass(text)
            if (kind === 0) return
            const confidence = wordCostCount > 0 ? 1 - wordCost / wordCostCount : 1
            area.remove(start, area.length)
            area.insert(start, "<span style=\"white-space:pre-wrap;" + window.callsignStyle(kind, confidence)
                        + "\">" + html(text) + "</span>")
        }
        function appendDecoded(text, cost) {
            if (area.length > 20000) {
                const cut = area.length - 15000
                area.remove(0, cut)
                wordStart = wordStart >= cut ? wordStart - cut : -1
            }
            const color = window.cwTextColor(cost)
            for (const part of text.split(/(\s+)/)) {
                if (!part.length) continue
                if (/^\s+$/.test(part)) {
                    finishWord()
                } else {
                    if (wordStart < 0) {
                        wordStart = area.length
                        word = ""
                        wordCost = 0
                        wordCostCount = 0
                        wordTransmitted = false
                    }
                    word += part
                    if (cost <= -2) wordTransmitted = true
                    else if (cost >= 0) { wordCost += cost * part.length; wordCostCount += part.length }
                }
                area.insert(area.length, span(part, color))
            }
        }
        clip: true
        TextArea {
            id: area
            objectName: textView.objectName + "Area"
            readOnly: true
            selectByMouse: true
            wrapMode: TextEdit.Wrap
            textFormat: TextEdit.RichText
            font.family: fixedFontFamily
            font.pixelSize: 15
            color: "#f1f5f9"
            background: Rectangle { color: "#10161e" }
            placeholderText: appController.connected ? textView.listeningText : "Connect to begin"
            placeholderTextColor: "#657384"
            TapHandler {
                // Double-click a word (a callsign) to pick it.
                onDoubleTapped: function(eventPoint) {
                    area.cursorPosition = area.positionAt(eventPoint.position.x, eventPoint.position.y)
                    area.selectWord()
                    const word = area.selectedText.trim()
                    if (word.length) textView.wordPicked(word)
                }
            }
            Component.onCompleted: {
                // Rebuild after the pane is recreated; colours restart neutral.
                if (textView.receiver.transcript.length)
                    textView.appendDecoded(textView.receiver.transcript, -1)
            }
            Connections {
                target: textView.receiver
                function onTextDecoded(text, cost) {
                    const bar = textView.ScrollBar.vertical
                    const atEnd = bar.position + bar.size >= 0.98
                    textView.appendDecoded(text, cost)
                    if (atEnd) Qt.callLater(function() { bar.position = 1.0 - bar.size })
                }
                function onTextCleared() { area.clear(); textView.wordStart = -1 }
            }
        }
    }

    component RttyToneMarker: Rectangle {
        required property bool upper
        required property var rtty
        required property string prefix
        readonly property bool mark: upper !== rtty.reverse
        readonly property double hz: rtty.center + (upper ? 1 : -1) * rtty.shift / 2
        objectName: prefix + (mark ? "RttyMarkMarker" : "RttySpaceMarker")
        x: Math.max(0, Math.min(parent.width - width, hz * parent.width / 3000 - width / 2))
        y: 12
        width: 2
        height: parent.height - 12
        color: mark ? "#ffd166" : "#65c7e8"
        Label {
            anchors.bottom: parent.bottom
            x: -width / 2
            text: parent.mark ? "M" : "S"
            color: parent.color
            font.pixelSize: 9
            font.bold: true
            style: Text.Outline
            styleColor: "#07101c"
        }
    }

    component RttyPanel: ColumnLayout {
        id: rttyPanel
        required property var rtty
        required property string receiverName
        // RTTY is sent on VFO A, so only the Main pane has the transmit controls.
        property bool transmitControls: false
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: rttyToolbar.implicitHeight + 6
            color: "#131a22"
            RowLayout {
                id: rttyToolbar
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 6
                spacing: 6
                ComboBox {
                    objectName: "rttyShift"
                    Layout.preferredWidth: 88
                    ToolTip.visible: hovered
                    ToolTip.text: "Shift between mark and space"
                    model: rttyPanel.rtty.shiftChoices
                    currentIndex: rttyPanel.rtty.shiftChoices.indexOf(rttyPanel.rtty.shift)
                    displayText: rttyPanel.rtty.shift + " Hz"
                    onActivated: function(index) { rttyPanel.rtty.shift = rttyPanel.rtty.shiftChoices[index] }
                }
                ComboBox {
                    objectName: "rttyBaud"
                    model: rttyPanel.rtty.baudChoices
                    currentIndex: {
                        const choices = rttyPanel.rtty.baudChoices
                        for (let i = 0; i < choices.length; ++i)
                            if (Math.abs(choices[i] - rttyPanel.rtty.baud) < 0.01) return i
                        return -1
                    }
                    displayText: rttyPanel.rtty.baud + " Bd"
                    Layout.preferredWidth: 96
                    onActivated: function(index) { rttyPanel.rtty.baud = rttyPanel.rtty.baudChoices[index] }
                }
                Button {
                    objectName: "rttyReverse"
                    text: "Rev"
                    checkable: true
                    checked: rttyPanel.rtty.reverse
                    onToggled: rttyPanel.rtty.reverse = checked
                    ToolTip.visible: hovered
                    ToolTip.text: "Reverse mark and space (use for LSB, or when text is garbled)"
                }
                Button {
                    text: "AFC"
                    checkable: true
                    checked: rttyPanel.rtty.afc
                    onToggled: rttyPanel.rtty.afc = checked
                    ToolTip.visible: hovered
                    ToolTip.text: "Follow slow frequency drift (±25 Hz)"
                }
                Rectangle {
                    // Decision quality: how cleanly mark and space separate.
                    objectName: "rttyQuality"
                    Layout.preferredWidth: 46
                    Layout.preferredHeight: 6
                    radius: 3
                    color: "#334150"
                    Rectangle {
                        width: parent.width * Math.max(0, Math.min(1, rttyPanel.rtty.quality))
                        height: parent.height
                        radius: 3
                        color: rttyPanel.rtty.quality > 0.6 ? "#66d19e" : rttyPanel.rtty.quality > 0.3 ? "#ffd166" : "#ef6b73"
                    }
                    ToolTip.visible: qualityHover.hovered
                    ToolTip.text: "Signal quality"
                    HoverHandler { id: qualityHover }
                }
                Label {
                    objectName: "rttyStatus"
                    Layout.fillWidth: true
                    Layout.minimumWidth: Math.min(implicitWidth, 80)
                    // The radio's own RTTY tones, when it is in its RTTY mode.
                    text: rttyPanel.rtty.status + (appController.radioToneNote.length > 0
                          ? "  ·  " + appController.radioToneNote : "")
                    color: "#8f9cac"
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    ToolTip.visible: rttyStatusHover.hovered && truncated
                    ToolTip.text: text
                    HoverHandler { id: rttyStatusHover }
                }
                ToolButton {
                    text: "⧉"
                    enabled: rttyView.length > 0
                    onClicked: rttyView.copyAll()
                    ToolTip.visible: hovered
                    ToolTip.text: "Copy all decoded text"
                }
                ToolButton {
                    text: "✕"
                    onClicked: rttyPanel.rtty.clearText()
                    ToolTip.visible: hovered
                    ToolTip.text: "Clear decoded text"
                }
            }
        }

        DecodedTextView {
            id: rttyView
            objectName: "rttyText"
            Layout.fillWidth: true
            Layout.fillHeight: true
            receiver: rttyPanel.rtty
            listeningText: "Listening for RTTY on " + rttyPanel.receiverName + "… Click a signal's centre on the waterfall to tune."
            onWordPicked: function(word) { appController.keyboard.captureCall(word) }
        }

        KeyboardQsoBar { mode: "RTTY"; Layout.fillWidth: true }
        MacroBar { mode: "RTTY"; visible: rttyPanel.transmitControls; Layout.fillWidth: true }
        KeyboardSendBar { mode: "RTTY"; visible: rttyPanel.transmitControls; Layout.fillWidth: true }

        Repeater {
            // F1-F8 send the RTTY macros; Esc stops. Active while this panel shows.
            model: rttyPanel.transmitControls && rttyPanel.visible ? 8 : 0
            delegate: Item {
                required property int index
                Shortcut {
                    sequence: "F" + (index + 1)
                    context: Qt.ApplicationShortcut
                    onActivated: appController.sendRttyMacro(index)
                }
            }
        }
        Shortcut {
            sequence: "Esc"
            enabled: rttyPanel.transmitControls && rttyPanel.visible && appController.rttyTransmitting
            context: Qt.ApplicationShortcut
            onActivated: appController.stopRtty()
        }
    }

    component ReceiverPane: Frame {
        id: receiverPane
        objectName: mainReceiver ? "mainReceiverPane" : "subReceiverPane"
        required property string receiverName
        required property bool mainReceiver
        required property string accentColor
        required property string dialFrequency
        required property var decodeModel
        required property var modeControl
        readonly property bool cwMode: mainReceiver ? appController.mainCwMode : appController.subCwMode
        readonly property bool rttyMode: mainReceiver ? appController.mainRttyMode : appController.subRttyMode
        readonly property bool textMode: cwMode || rttyMode
        readonly property var cw: mainReceiver ? appController.mainCw : appController.subCw
        readonly property var rtty: mainReceiver ? appController.mainRtty : appController.subRtty

        padding: 0
        background: Rectangle {
            color: "#171e27"
            border.color: "#344150"
            radius: 7
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(58, receiverControls.implicitHeight + 12)
                color: "#1d2631"
                radius: 7
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 10
                    Rectangle {
                        Layout.preferredWidth: 5
                        Layout.fillHeight: true
                        Layout.topMargin: 10
                        Layout.bottomMargin: 10
                        radius: 3
                        color: accentColor
                    }
                    ColumnLayout {
                        spacing: 0
                        Label { text: receiverPane.width < 450 ? (mainReceiver ? "MAIN" : "SUB") : receiverName; font.bold: true; font.pixelSize: 16 }
                        ToolButton {
                            objectName: mainReceiver ? "mainFrequencyButton" : "subFrequencyButton"
                            text: dialFrequency
                            padding: 0
                            onClicked: frequencyDialog.openFor(mainReceiver, dialFrequency)
                            ToolTip.visible: hovered
                            ToolTip.text: "Enter a dial frequency"
                            background: Item {}
                            contentItem: Label {
                                text: parent.text
                                font.family: fixedFontFamily
                                color: appController.radioOperationStatus === "TX" ? "#ef6b73" : accentColor
                                font.pixelSize: 15
                            }
                        }

                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        Repeater {
                            model: mainReceiver ? appController.mainMeterBars : appController.subMeterBars
                            delegate: RowLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 3
                                Label { text: modelData.label; font.pixelSize: 9; color: "#66d19e"; Layout.preferredWidth: 55 }
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 16
                                    Layout.preferredHeight: 4
                                    color: "#334150"
                                    Rectangle { width: parent.width * modelData.fraction; height: parent.height; color: modelData.label.indexOf("SWR") === 0 && modelData.fraction > 0.5 ? "#ef6b73" : "#66d19e" }
                                }
                            }
                        }
                        Label {
                            property double slotMs: receiverMode.currentText === "FT4" ? 7500 : receiverMode.currentText === "FT2" ? 3750 : 15000
                            text: receiverPane.rttyMode
                                  ? "RTTY  " + receiverPane.rtty.center.toFixed(0) + " Hz  "
                                    + receiverPane.rtty.shift + "/" + receiverPane.rtty.baud
                                  : receiverPane.cwMode
                                  ? "CW  " + (receiverPane.cw.pitch > 0 ? receiverPane.cw.pitch.toFixed(0) + " Hz  " : "")
                                    + (receiverPane.cw.speed > 0 ? receiverPane.cw.speed.toFixed(0) + " WPM" : "")
                                  : (Math.floor(window.utcNow / slotMs) % 2 === 0 ? "EVEN" : "ODD")
                                    + "  " + ((slotMs - window.utcNow % slotMs) / 1000).toFixed(1) + " s"
                            font.pixelSize: 10
                            color: "#aeb9c6"
                        }
                    }
                    GridLayout {
                        id: receiverControls
                        columns: receiverPane.width < 600 ? 1 : 2
                        rowSpacing: 4
                        columnSpacing: 10
                        ComboBox {
                            id: frequencyPreset
                            objectName: mainReceiver ? "mainFrequencyPreset" : "subFrequencyPreset"
                            implicitContentWidthPolicy: ComboBox.WidestText
                            Layout.preferredWidth: Math.max(156, implicitWidth)
                            Layout.minimumWidth: Layout.preferredWidth
                            model: receiverMode.currentText === "RTTY" ? window.rttyFrequencies
                                   : receiverMode.currentText === "CW" ? window.cwFrequencies
                                   : receiverMode.currentText === "FT4" ? window.ft4Frequencies
                                   : receiverMode.currentText === "FT2" ? window.ft2Frequencies : window.ft8Frequencies
                            textRole: "label"
                            currentIndex: {
                                const mhz = parseFloat(dialFrequency)
                                for (let i = 0; i < model.length; ++i)
                                    if (Math.abs(parseFloat(model[i].mhz) - mhz) < 0.0000005) return i
                                return -1
                            }
                            displayText: currentIndex < 0 ? "Dial…" : currentText
                            enabled: appController.connected
                            onActivated: function(index) {
                                appController.tuneReceiver(mainReceiver, model[index].mhz)
                            }
                            ToolTip.visible: hovered
                            ToolTip.text: "Common " + receiverMode.currentText + " dial frequencies"
                        }
                        ComboBox {
                            id: receiverMode
                            objectName: mainReceiver ? "mainDecodeMode" : "subDecodeMode"
                            Layout.preferredWidth: receiverPane.width < 450 ? 68 : 82
                            model: window.decodeModes
                            enabled: !appController.connected ||
                                     (appController.radioOperationStatus.indexOf("RX") === 0 &&
                                      appController.radioOperationStatus !== "RX/TX unknown" &&
                                      !appController.txPreviewRunning)
                            onActivated: {
                                if (mainReceiver)
                                    appController.setMainDecodeMode(currentText)
                                else
                                    appController.setSubDecodeMode(currentText)
                            }
                            Connections {
                                target: appController
                                // Keep the selector in step when a text mode is entered or left elsewhere.
                                function onTextModeChanged() {
                                    if (receiverPane.cwMode) receiverMode.currentIndex = window.decodeModeIndex("CW")
                                    else if (receiverPane.rttyMode) receiverMode.currentIndex = window.decodeModeIndex("RTTY")
                                    else if (receiverMode.currentText === "CW" || receiverMode.currentText === "RTTY")
                                        receiverMode.currentIndex = 0
                                }
                            }
                            Component.onCompleted: {
                                modeControl.control = receiverMode
                                currentIndex = receiverPane.cwMode ? window.decodeModeIndex("CW")
                                    : receiverPane.rttyMode ? window.decodeModeIndex("RTTY")
                                    : window.decodeModeIndex(mainReceiver ? appController.savedMainMode : appController.savedSubMode)
                            }
                        }
                    }

                }
            }

            Rectangle {
                // The radio's own panadapter (K4 PAN, Icom scope): what is
                // above and below on the band. Click a signal to tune to it.
                id: rfSpectrumFrame
                objectName: mainReceiver ? "mainRfSpectrum" : "subRfSpectrum"
                Layout.fillWidth: true
                Layout.preferredHeight: spectrumSettings.show ? 120 : 18
                visible: receiverPane.textMode && rfSpectrum.hasData
                color: "#07101c"
                border.color: "#22303f"
                SpectrumItem {
                    id: rfSpectrum
                    anchors.fill: parent
                    visible: spectrumSettings.show
                    zoom: mainReceiver ? spectrumSettings.mainZoom : spectrumSettings.subZoom
                    // DX cluster spots in view; re-read when spots arrive or the view moves.
                    spots: appController.clusterRevision >= 0 && hasData
                           ? appController.clusterSpots(mainReceiver, viewLowHz, viewHighHz) : []
                    onZoomChanged: {
                        if (mainReceiver) spectrumSettings.mainZoom = zoom
                        else spectrumSettings.subZoom = zoom
                    }
                }
                Label {
                    visible: !spectrumSettings.show
                    anchors.verticalCenter: parent.verticalCenter
                    x: 6
                    text: "Band spectrum hidden"
                    color: "#8f9cac"
                    font.pixelSize: 10
                }
                MouseArea {
                    id: rfSpectrumMouse
                    anchors.fill: parent
                    enabled: spectrumSettings.show
                    hoverEnabled: true
                    cursorShape: Qt.CrossCursor
                    readonly property var hoveredSpot: containsMouse ? rfSpectrum.spotAt(mouseX, mouseY) : ({})
                    onClicked: function(mouse) {
                        // A spot label tunes to the spotted frequency exactly.
                        const spot = rfSpectrum.spotAt(mouse.x, mouse.y)
                        const hz = spot.hz !== undefined ? spot.hz : rfSpectrum.frequencyAt(mouse.x)
                        if (hz > 0) appController.tuneToRf(mainReceiver, hz)
                    }
                    onWheel: function(wheel) {
                        const step = wheel.angleDelta.y > 0 ? 1.25 : 0.8
                        rfSpectrum.zoom = Math.max(1, Math.min(rfSpectrum.maxZoom, rfSpectrum.zoom * step))
                    }
                    ToolTip.visible: containsMouse
                    ToolTip.delay: 300
                    ToolTip.text: hoveredSpot.tip !== undefined ? hoveredSpot.tip + " — click to tune"
                                  : ((rfSpectrum.viewLowHz + Math.max(0, Math.min(1, mouseX / width))
                                   * (rfSpectrum.viewHighHz - rfSpectrum.viewLowHz)) / 1e6).toFixed(4) + " MHz — click to tune"
                                  + (receiverPane.cwMode ? " (signal lands on your pitch)" : " (signal lands on the RTTY centre)")
                }
                Row {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 2
                    spacing: 0
                    ToolButton {
                        visible: spectrumSettings.show
                        width: 22; height: 18; padding: 0
                        text: "−"
                        enabled: rfSpectrum.zoom > 1.01
                        onClicked: rfSpectrum.zoom = Math.max(1, rfSpectrum.zoom / 2)
                        ToolTip.visible: hovered
                        ToolTip.text: "Wider (" + ((rfSpectrum.viewHighHz - rfSpectrum.viewLowHz) / 1000).toFixed(1) + " kHz shown; mouse wheel zooms)"
                    }
                    ToolButton {
                        visible: spectrumSettings.show
                        width: 22; height: 18; padding: 0
                        text: "+"
                        enabled: rfSpectrum.zoom < rfSpectrum.maxZoom - 0.01
                        onClicked: rfSpectrum.zoom = Math.min(rfSpectrum.maxZoom, rfSpectrum.zoom * 2)
                        ToolTip.visible: hovered
                        ToolTip.text: "Narrower"
                    }
                    ToolButton {
                        width: 22; height: 18; padding: 0
                        text: spectrumSettings.show ? "▴" : "▾"
                        onClicked: spectrumSettings.show = !spectrumSettings.show
                        ToolTip.visible: hovered
                        ToolTip.text: spectrumSettings.show ? "Hide the band spectrum" : "Show the band spectrum"
                    }
                }
                Timer {
                    // Hide when the radio stops sending its spectrum.
                    id: rfSpectrumStale
                    interval: 3000
                    onTriggered: rfSpectrum.clear()
                }
                Connections {
                    target: appController
                    function onPanadapterReady(main, info, levels) {
                        if (main !== receiverPane.mainReceiver) return
                        rfSpectrum.setFrame(info, levels)
                        rfSpectrumStale.restart()
                    }
                    function onConnectionStateChanged() {
                        rfSpectrum.clear()
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 56
                color: "#07101c"
                WaterfallItem {
                    id: waterfall
                    objectName: mainReceiver ? "mainWaterfall" : "subWaterfall"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 44
                    historyDepth: 44
                    gain: mainReceiver ? waterfallSettings.mainGain : waterfallSettings.subGain
                    contrast: mainReceiver ? waterfallSettings.mainContrast : waterfallSettings.subContrast
                }
                Label { text: "0"; x: 3; y: 0; color: "#aeb9c6"; font.pixelSize: 10 }
                Label { text: "1500 Hz"; anchors.horizontalCenter: parent.horizontalCenter; y: 0; color: "#aeb9c6"; font.pixelSize: 10 }
                Label { text: "3000"; anchors.right: parent.right; anchors.rightMargin: 3; y: 0; color: "#aeb9c6"; font.pixelSize: 10 }
                Rectangle {
                    property int cursorHz: mainReceiver ? appController.mainRxAudioFrequency : appController.subRxAudioFrequency
                    objectName: mainReceiver ? "mainRxMarker" : "subRxMarker"
                    visible: !receiverPane.textMode
                    x: Math.max(0, Math.min(parent.width - width, cursorHz * parent.width / 3000 - width / 2))
                    y: 12
                    width: 4
                    height: parent.height - 12
                    color: "#42df85"
                    opacity: 0.9
                    Label {
                        anchors.bottom: parent.bottom
                        x: Math.max(-parent.x, Math.min(parent.parent.width - parent.x - width, (parent.width - width) / 2))
                        text: "RX " + parent.cursorHz + " Hz"
                        color: "#42df85"
                        font.pixelSize: 9
                        style: Text.Outline
                        styleColor: "#07101c"
                    }
                }
                Rectangle {
                    objectName: mainReceiver ? "mainTxMarker" : "subTxMarker"
                    property int txHz: mainReceiver ? appController.mainTxAudioFrequency : appController.subTxAudioFrequency
                    x: Math.max(0, Math.min(parent.width - width, txHz * parent.width / 3000 - width / 2))
                    y: 12
                    width: 2
                    height: parent.height - 12
                    color: "#ff565f"
                    visible: appController.transmitSupported && !receiverPane.textMode
                    Label {
                        anchors.top: parent.top
                        x: Math.max(-parent.x, Math.min(parent.parent.width - parent.x - width, (parent.width - width) / 2))
                        text: "TX " + parent.txHz + " Hz"
                        color: "#ff777e"
                        font.pixelSize: 9
                        style: Text.Outline
                        styleColor: "#07101c"
                    }
                }
                Rectangle {
                    // ggmorse searches only this band once the operator narrows it.
                    objectName: mainReceiver ? "mainCwPitchWindow" : "subCwPitchWindow"
                    visible: receiverPane.cwMode && receiverPane.cw.supportsTuning
                    property int low: receiverPane.cw.pitchCenter > 0 ? receiverPane.cw.pitchCenter - 150 : 200
                    property int high: receiverPane.cw.pitchCenter > 0 ? receiverPane.cw.pitchCenter + 150 : 1200
                    x: low * parent.width / 3000
                    width: (high - low) * parent.width / 3000
                    y: 12
                    height: parent.height - 12
                    color: "#3365c7e8"
                    border.color: "#6665c7e8"
                    border.width: 1
                }
                Rectangle {
                    objectName: mainReceiver ? "mainCwPitchMarker" : "subCwPitchMarker"
                    visible: receiverPane.cwMode && receiverPane.cw.pitch > 0
                    x: Math.max(0, Math.min(parent.width - width, receiverPane.cw.pitch * parent.width / 3000 - width / 2))
                    y: 12
                    width: 3
                    height: parent.height - 12
                    color: "#ffd166"
                    Label {
                        anchors.bottom: parent.bottom
                        x: Math.max(-parent.x, Math.min(parent.parent.width - parent.x - width, (parent.width - width) / 2))
                        text: "CW " + receiverPane.cw.pitch.toFixed(0) + " Hz"
                        color: "#ffd166"
                        font.pixelSize: 9
                        style: Text.Outline
                        styleColor: "#07101c"
                    }
                }
                // RTTY mark (M) and space (S) tones around the tuned centre.
                RttyToneMarker { upper: true; rtty: receiverPane.rtty; visible: receiverPane.rttyMode; prefix: mainReceiver ? "main" : "sub" }
                RttyToneMarker { upper: false; rtty: receiverPane.rtty; visible: receiverPane.rttyMode; prefix: mainReceiver ? "main" : "sub" }
                MouseArea {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.topMargin: 12
                    anchors.bottom: parent.bottom
                    objectName: mainReceiver ? "mainWaterfallMouse" : "subWaterfallMouse"
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: Qt.CrossCursor
                    // secondary = right-click, or press-and-hold on a touch screen.
                    function pick(x, secondary) {
                        const hz = window.waterfallFrequency(x, width)
                        if (receiverPane.rttyMode) {
                            receiverPane.rtty.tune(hz, !secondary)
                            return
                        }
                        if (receiverPane.cwMode) {
                            receiverPane.cw.setPitchCenter(secondary ? 0 : hz)
                            return
                        }
                        appController.setWaterfallFrequency(mainReceiver, hz, secondary)
                    }
                    onClicked: function(mouse) { pick(mouse.x, mouse.button === Qt.RightButton) }
                    // iPad: a finger has no right button. Holding counts as one;
                    // MouseArea then skips the click on release.
                    onPressAndHold: function(mouse) {
                        if (!window.tabletWindow || mouse.button !== Qt.LeftButton) {
                            mouse.accepted = false
                            return
                        }
                        pick(mouse.x, true)
                    }
                    ToolTip.visible: containsMouse && !window.tabletWindow
                    ToolTip.text: receiverPane.rttyMode
                                  ? "Left-click a signal's centre: tune and snap to it. Right-click: tune exactly here."
                                  : receiverPane.cwMode
                                  ? (receiverPane.cw.supportsTuning
                                     ? "Left-click: decode CW within ±150 Hz of this pitch. Right-click: search 200–1200 Hz."
                                     : "The neural decoders find the CW tone themselves (DeepCW listens at 400–1200 Hz).")
                                  : appController.houndMode
                                  ? "Hound controls the red TX offset during an exchange. Left-click sets RX; right-click stops Hound and sets normal held TX."
                                  : "Left-click: RX (green). Right-click: held TX (red); changing TX stops transmission."
                    hoverEnabled: true
                }
                ToolButton {
                    anchors.right: parent.right
                    anchors.rightMargin: 34
                    y: -4
                    width: 28
                    height: 22
                    text: "⚙"
                    onClicked: waterfallControls.open()
                    ToolTip.visible: hovered
                    ToolTip.text: "Waterfall gain and contrast"
                }
                Popup {
                    id: waterfallControls
                    x: parent.width - width
                    y: 22
                    width: 250
                    padding: 12
                    ColumnLayout {
                        width: parent.width
                        Label { text: receiverName + " waterfall"; font.bold: true }
                        Label { text: "Gain"; color: "#aeb9c6" }
                        Slider {
                            Layout.fillWidth: true
                            from: -0.5; to: 0.5; stepSize: 0.02
                            value: mainReceiver ? waterfallSettings.mainGain : waterfallSettings.subGain
                            onMoved: {
                                if (mainReceiver) waterfallSettings.mainGain = value
                                else waterfallSettings.subGain = value
                            }
                        }
                        Label { text: "Contrast"; color: "#aeb9c6" }
                        Slider {
                            Layout.fillWidth: true
                            from: 0.5; to: 2.0; stepSize: 0.05
                            value: mainReceiver ? waterfallSettings.mainContrast : waterfallSettings.subContrast
                            onMoved: {
                                if (mainReceiver) waterfallSettings.mainContrast = value
                                else waterfallSettings.subContrast = value
                            }
                        }
                        Button {
                            text: "Reset"
                            onClicked: {
                                if (mainReceiver) {
                                    waterfallSettings.mainGain = 0.0
                                    waterfallSettings.mainContrast = 1.0
                                } else {
                                    waterfallSettings.subGain = 0.0
                                    waterfallSettings.subContrast = 1.0
                                }
                            }
                        }
                    }
                }
                Connections {
                    target: appController
                    function onSpectrumReady(main, bins) {
                        if (main !== receiverPane.mainReceiver) return
                        waterfall.appendSpectrum(bins)
                    }
                    function onConnectionStateChanged() {
                        waterfall.clear()
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 23
                visible: !receiverPane.textMode
                color: "#131a22"
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 3
                    anchors.rightMargin: 3
                    spacing: 3
                    Label { text: "UTC"; Layout.preferredWidth: 72; color: "#8f9cac"; font.pixelSize: 11 }
                    Label { text: "dB"; Layout.preferredWidth: 30; color: "#8f9cac"; font.pixelSize: 11 }
                    Label { text: "DT"; Layout.preferredWidth: 42; color: "#8f9cac"; font.pixelSize: 11 }
                    Label { text: "Hz"; Layout.preferredWidth: 50; color: "#8f9cac"; font.pixelSize: 11 }
                    Label { text: "MESSAGE"; Layout.fillWidth: true; color: "#8f9cac"; font.pixelSize: 11 }
                    Label { text: "DIST / AZ"; visible: parent.width >= 560; Layout.preferredWidth: 92; color: "#8f9cac"; font.pixelSize: 11 }
                }
            }

            CwPanel {
                visible: receiverPane.cwMode
                Layout.fillWidth: true
                Layout.fillHeight: true
                cw: receiverPane.cw
                receiverName: receiverPane.receiverName
                transmitControls: receiverPane.mainReceiver
            }

            RttyPanel {
                visible: receiverPane.rttyMode
                Layout.fillWidth: true
                Layout.fillHeight: true
                rtty: receiverPane.rtty
                receiverName: receiverPane.receiverName
                transmitControls: receiverPane.mainReceiver
            }

            ListView {
                id: decodeList
                objectName: receiverPane.mainReceiver ? "mainDecodeList" : "subDecodeList"
                visible: !receiverPane.textMode
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: decodeModel.viewModel
                boundsBehavior: Flickable.StopAtBounds
                function followLatest() {
                    Qt.callLater(function() {
                        decodeList.forceLayout()
                        decodeList.positionViewAtEnd()
                    })
                }
                onCountChanged: followLatest()
                Connections {
                    target: decodeList.model
                    function onRowsInserted() { decodeList.followLatest() }
                }
                delegate: Rectangle {
                    required property int index
                    required property string utc
                    required property real snr
                    required property real deltaTime
                    required property real frequency
                    required property string messageText
                    required property bool isSelected
                    required property bool periodStart
                    required property bool workedToday
                    required property bool newCall
                    required property bool newDxcc
                    required property int sourceRow
                    required property string countryName
                    required property bool newGrid
                    required property string resolvedGrid
                    required property int distanceKm
                    required property int bearing
                    required property bool lotwUser
                    required property bool transmitted
                    required property bool apDecoded
                    required property string heardMe
                    required property string heardMeText
                    width: decodeList.width
                    height: 23
                    property string ruleColor: transmitted ? "" : window.highlightColor(messageText)
                    property color textColor: transmitted ? "#111111" : "#cbd6e2"
                    color: transmitted ? "#f2d14b" : ruleColor.length ? ruleColor : newDxcc ? "#594420" : newGrid ? "#24425e" : newCall ? "#234638" : (index % 2 ? "#171e27" : "#1a222c")
                    border.width: isSelected ? 2 : 0
                    border.color: "#65c7e8"
                    Rectangle {
                        visible: periodStart
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        height: 1
                        color: "#526579"
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 3
                        anchors.rightMargin: 3
                        spacing: 3
                        Label { text: utc; Layout.preferredWidth: 72; font.family: fixedFontFamily; font.pixelSize: 11; color: textColor }
                        Label { text: transmitted ? "TX" : snr.toFixed(0); Layout.preferredWidth: 30; font.family: fixedFontFamily; font.pixelSize: 11; font.bold: transmitted; color: textColor }
                        Label { text: transmitted ? "" : deltaTime.toFixed(2); Layout.preferredWidth: 42; font.family: fixedFontFamily; font.pixelSize: 11; color: textColor }
                        Label { text: frequency.toFixed(0); Layout.preferredWidth: 50; font.family: fixedFontFamily; font.pixelSize: 11; color: textColor }
                        Item {
                            visible: appController.heardMeEnabled
                            Layout.preferredWidth: 10
                            Layout.preferredHeight: 10
                            Rectangle {
                                anchors.fill: parent
                                visible: heardMe.length > 0
                                radius: 5
                                color: heardMe === "strong" ? "#35d04f" : heardMe === "medium" ? "#ffe03a"
                                       : heardMe === "weak" ? "#ff8a1f" : "#a9b4c0"
                                border.width: 1
                                border.color: "#10161d"
                            }
                        }
                        Label {
                            text: messageText
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.family: fixedFontFamily
                            font.pixelSize: 12
                            font.bold: true
                            font.strikeout: workedToday
                            color: transmitted ? "#111111" : "#f1f5f9"
                        }
                        Label {
                            visible: apDecoded
                            text: "AP"
                            color: "#e8b765"
                            font.pixelSize: 10
                            font.bold: true
                        }
                        Label {
                            visible: lotwUser
                            text: "L"
                            color: "#7fd8a0"
                            font.pixelSize: 10
                            font.bold: true
                        }
                        Label {
                            text: countryName
                            color: "#b9cbd5"
                            font.pixelSize: 10
                            Layout.preferredWidth: Math.min(implicitWidth, decodeList.width * 0.4)
                            Layout.minimumWidth: 0
                            elide: Text.ElideRight
                        }
                        Label {
                            visible: decodeList.width >= 560
                            text: distanceKm >= 0 ? window.formatDistance(distanceKm) + " " + bearing + "°" : ""
                            Layout.preferredWidth: 92
                            font.family: fixedFontFamily
                            font.pixelSize: 10
                            color: "#9fb2c4"
                            elide: Text.ElideRight
                        }
                    }
                    ToolTip.visible: decodeHover.hovered && (transmitted || countryName.length > 0 || heardMeText.length > 0)
                    ToolTip.delay: transmitted ? 500 : 0
                    ToolTip.text: transmitted ? "Sent by this station" : countryName + (resolvedGrid.length ? " · " + resolvedGrid : "")
                                  + (distanceKm >= 0 ? " · " + window.formatDistance(distanceKm) + " at " + bearing + "°" : "")
                                  + (heardMeText.length ? " · " + heardMeText : "")
                                  + (lotwUser ? " · LoTW user" : "")
                                  + (apDecoded ? " · Decoded with QSO context (AP)" : "")
                                  + (workedToday ? " · Worked today (UTC), same band/mode" : "")
                                  + (newDxcc ? " · New DXCC on band/mode" : newGrid ? " · New grid on band/mode"
                                     : newCall ? " · New callsign on band/mode" : "")
                    HoverHandler { id: decodeHover }
                    MouseArea {
                        anchors.fill: parent
                        enabled: !transmitted
                        cursorShape: Qt.PointingHandCursor
                        onClicked: appController.activateDecode(mainReceiver, sourceRow)
                    }
                }
                Label {
                    anchors.centerIn: parent
                    visible: decodeList.count === 0
                    text: decodeModel.unworkedOnly ? "No unworked CQ / RR73 / 73 decodes"
                          : appController.connected ? "Listening for " + receiverName + "…" : "Connect to begin"
                    color: "#657384"
                }
            }
        }
    }

    QtObject { id: mainModeHolder; property var control: null }
    QtObject { id: subModeHolder; property var control: null }
    Connections {
        target: appController
        function onProfileChanged() { window.restoreProfile() }
    }

    Dialog {
        id: macroEditor
        objectName: "macroEditor"
        property string mode: "CW"
        property var rows: []
        function openFor(mode) {
            macroEditor.mode = mode
            load()
            open()
        }
        function load() {
            const source = mode === "CW" ? appController.keyboard.cwMacros : appController.keyboard.rttyMacros
            rows = source.map(function(m) { return { label: m.label, text: m.text } })
            myName.text = appController.keyboard.myName
        }
        title: mode + " macros"
        modal: true
        anchors.centerIn: parent
        width: Math.min(window.width - 40, 760)
        standardButtons: Dialog.Save | Dialog.Cancel
        onAccepted: {
            appController.keyboard.myName = myName.text
            appController.keyboard.saveMacros(mode, rows)
        }
        ColumnLayout {
            anchors.fill: parent
            spacing: 6
            TabBar {
                Layout.fillWidth: true
                currentIndex: macroEditor.mode === "RTTY" ? 1 : 0
                TabButton { text: "CW"; onClicked: { macroEditor.mode = "CW"; macroEditor.load() } }
                TabButton { text: "RTTY"; onClicked: { macroEditor.mode = "RTTY"; macroEditor.load() } }
            }
            Repeater {
                model: macroEditor.rows.length
                delegate: RowLayout {
                    required property int index
                    Layout.fillWidth: true
                    Label { text: "F" + (index + 1); Layout.preferredWidth: 26 }
                    TextField {
                        Layout.preferredWidth: 110
                        placeholderText: "Label"
                        maximumLength: 12
                        text: macroEditor.rows[index].label
                        onTextEdited: macroEditor.rows[index].label = text
                    }
                    TextField {
                        objectName: "macroText" + (index + 1)
                        Layout.fillWidth: true
                        placeholderText: "Text, e.g. {CALL} DE {MYCALL} K"
                        font.family: fixedFontFamily
                        text: macroEditor.rows[index].text
                        onTextEdited: macroEditor.rows[index].text = text
                    }
                }
            }
            RowLayout {
                Label { text: "My name ({MYNAME})" }
                TextField { id: myName; Layout.preferredWidth: 160 }
                Item { Layout.fillWidth: true }
                Button {
                    text: "Restore defaults"
                    onClicked: {
                        macroEditor.rows = appController.keyboard.defaultMacros(macroEditor.mode)
                            .map(function(m) { return { label: m.label, text: m.text } })
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: "#aeb9c6"
                font.pixelSize: 11
                text: "Tokens: " + appController.keyboard.tokens.join("  ")
                      + "\n{CALL} {NAME} {RSTR} {EXCH} come from the contact fields; {MYCALL} and {MYGRID} from Settings."
                      + " {NR} is the serial number and {CUTNR} the same with cut numbers (0→T, 9→N)."
                      + " {LOG} logs the QSO after sending. CW prosigns: <AR> <SK> <BT> <KN> <AS>."
            }
        }
    }

    Dialog {
        id: settingsDialog
        title: "Station Settings"
        modal: true
        anchors.centerIn: parent
        width: 360
        standardButtons: Dialog.Save | Dialog.Cancel
        onOpened: {
            settingsCallsign.text = appController.stationCallsign
            settingsGrid.text = appController.stationGrid
            udpEnabled.checked = appController.wsjtUdpEnabled
            udpHost.text = appController.wsjtUdpHost
            udpPort.value = appController.wsjtUdpPort
            udpRemoteTx.checked = appController.wsjtUdpRemoteTx
            callAttempts.value = appController.callAttempts
            callerPolicy.currentIndex = appController.callerPolicy
            txWatchdog.value = appController.txWatchdogMinutes
            apDecoding.checked = appController.apDecoding
            ntpClockCheck.checked = appController.ntpClockCheck
            decodeLogCheck.checked = appController.decodeLog
            workNextCallerCheck.checked = appController.workNextCaller
            cqClearFrequencyCheck.checked = appController.cqClearFrequency
            contestCombo.currentIndex = appController.contest
            fieldDayExchange.text = appController.fieldDayExchange
            roundupExchange.text = appController.roundupExchange
            lotwUsers.checked = appController.lotwEnabled
            pskReporter.checked = appController.pskReporterEnabled
            heardMeCheck.checked = appController.heardMeEnabled
            clusterEnabled.checked = appController.dxClusterEnabled
            clusterHost.text = appController.dxClusterHost
            clusterPort.value = appController.dxClusterPort
            distanceMiles.checked = aidSettings.miles
            alertNewDxcc.checked = aidSettings.alertNewDxcc
            alertNewGrid.checked = aidSettings.alertNewGrid
            alertWatched.checked = aidSettings.alertWatched
            settingsCallsign.forceActiveFocus()
        }
        onAccepted: {
            appController.setStationIdentity(settingsCallsign.text,
                                              settingsGrid.text)
            appController.setWsjtUdpSettings(udpEnabled.checked, udpHost.text,
                                             udpPort.value)
            appController.setWsjtUdpRemoteTx(udpRemoteTx.checked)
            appController.setCallAttempts(callAttempts.value)
            appController.setApDecoding(apDecoding.checked)
            appController.setNtpClockCheck(ntpClockCheck.checked)
            appController.setDecodeLog(decodeLogCheck.checked)
            appController.setWorkNextCaller(workNextCallerCheck.checked)
            appController.setCqClearFrequency(cqClearFrequencyCheck.checked)
            appController.setContest(contestCombo.currentIndex, fieldDayExchange.text, roundupExchange.text)
            appController.setOperatingAids(callerPolicy.currentIndex, txWatchdog.value,
                                           lotwUsers.checked, pskReporter.checked)
            appController.heardMeEnabled = heardMeCheck.checked
            appController.setDxCluster(clusterEnabled.checked, clusterHost.text, clusterPort.value)
            aidSettings.miles = distanceMiles.checked
            aidSettings.alertNewDxcc = alertNewDxcc.checked
            aidSettings.alertNewGrid = alertNewGrid.checked
            aidSettings.alertWatched = alertWatched.checked
        }
        background: Rectangle { color: "#171e27"; border.color: "#405063"; radius: 7 }
        height: Math.min(implicitHeight, window.height - 40)
        ScrollView {
            anchors.fill: parent
            contentWidth: availableWidth
        ColumnLayout {
            width: parent.width
            spacing: 10
            Label { text: "Callsign"; color: "#aeb9c6" }
            TextField {
                id: settingsCallsign
                Layout.fillWidth: true
                placeholderText: "AA5SH"
                font.capitalization: Font.AllUppercase
                color: "#eef4fa"
                placeholderTextColor: "#8492a2"
                background: Rectangle { color: "#202a36"; border.color: settingsCallsign.activeFocus ? "#65c7e8" : "#405063"; radius: 4 }
            }
            Label { text: "Maidenhead grid"; color: "#aeb9c6" }
            TextField {
                id: settingsGrid
                Layout.fillWidth: true
                placeholderText: "EM00"
                font.capitalization: Font.AllUppercase
                color: "#eef4fa"
                placeholderTextColor: "#8492a2"
                background: Rectangle { color: "#202a36"; border.color: settingsGrid.activeFocus ? "#65c7e8" : "#405063"; radius: 4 }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "TX attempts per message"; Layout.fillWidth: true; color: "#aeb9c6" }
                SpinBox {
                    id: callAttempts
                    from: 1
                    to: 10
                    value: 3
                    editable: true
                    Layout.preferredWidth: 105
                }
            }
            CheckBox {
                id: udpEnabled
                text: "WSJT-X UDP (GridTracker, JTAlert, loggers)"
            }
            RowLayout {
                Layout.fillWidth: true
                enabled: udpEnabled.checked
                TextField {
                    id: udpHost
                    Layout.fillWidth: true
                    placeholderText: "127.0.0.1"
                }
                SpinBox {
                    id: udpPort
                    from: 1
                    to: 65535
                    value: 2237
                    editable: true
                    Layout.preferredWidth: 105
                }
            }
            CheckBox {
                id: udpRemoteTx
                objectName: "udpRemoteTxCheck"
                enabled: udpEnabled.checked
                text: "Let other apps start a call (Reply)"
                ToolTip.visible: hovered
                ToolTip.text: "Off: a double-click in GridTracker/JTAlert only selects the station. "
                              + "Halt TX from other apps always works."
            }
            Label { text: "Operating aids"; color: "#65c7e8"; font.bold: true; Layout.topMargin: 6 }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Next station (CQ callers / Auto Reply)"; Layout.fillWidth: true; color: "#aeb9c6" }
                ComboBox {
                    id: callerPolicy
                    objectName: "callerPolicyCombo"
                    model: ["First to call", "Strongest", "New DXCC first"]
                    Layout.preferredWidth: 150
                }
            }
            CheckBox {
                id: workNextCallerCheck
                objectName: "workNextCallerCheck"
                text: "After a contact I started, answer the next station calling me"
                ToolTip.visible: hovered
                ToolTip.text: "When a contact you started by clicking ends, a station that called you "
                              + "during it is answered right away, picked by the Next station rule."
            }
            CheckBox {
                id: cqClearFrequencyCheck
                objectName: "cqClearFrequencyCheck"
                text: "Call CQ on a clear frequency (move TX if it is busy)"
                ToolTip.visible: hovered
                ToolTip.text: "When you press Call CQ and another station was heard on your TX frequency "
                              + "in the last minute, TX moves to the nearest clear spot first."
            }
            Label { text: "Contest (FT8/FT4)"; color: "#65c7e8"; font.bold: true; Layout.topMargin: 6 }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Exchange messages"; Layout.fillWidth: true; color: "#aeb9c6" }
                ComboBox {
                    id: contestCombo
                    objectName: "contestCombo"
                    model: ["None (normal QSOs)", "ARRL Field Day", "RTTY Roundup"]
                    Layout.preferredWidth: 190
                    ToolTip.visible: hovered
                    ToolTip.text: "Calls CQ FD / CQ RU and sends the contest exchange instead of grid and report, "
                                  + "as WSJT-X does. Contacts end on RR73; dupes are checked across both UTC days."
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: contestCombo.currentIndex === 1
                Label { text: "My Field Day exchange (class and section, e.g. 1D STX)"; Layout.fillWidth: true; color: "#aeb9c6" }
                TextField {
                    id: fieldDayExchange
                    objectName: "fieldDayExchange"
                    Layout.preferredWidth: 110
                    placeholderText: "1D STX"
                    font.capitalization: Font.AllUppercase
                    color: appController.validContestExchange(1, text) ? palette.text : "#e06c6c"
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: contestCombo.currentIndex === 2
                Label { text: "My RTTY Roundup exchange (state or province, e.g. TX)"; Layout.fillWidth: true; color: "#aeb9c6" }
                TextField {
                    id: roundupExchange
                    objectName: "roundupExchange"
                    Layout.preferredWidth: 110
                    placeholderText: "TX"
                    font.capitalization: Font.AllUppercase
                    color: appController.validContestExchange(2, text) ? palette.text : "#e06c6c"
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: "CQ watchdog (minutes without a reply, 0 = off)"
                    Layout.fillWidth: true
                    color: "#aeb9c6"
                    ToolTip.visible: watchdogHover.hovered
                    ToolTip.text: "Stops calling CQ when nobody has answered for this long. Auto Reply and "
                                  + "calls to a station are not timed: they give up after the TX attempts above."
                    HoverHandler { id: watchdogHover }
                }
                SpinBox {
                    id: txWatchdog
                    from: 0
                    to: 60
                    value: 6
                    editable: true
                    Layout.preferredWidth: 105
                }
            }
            CheckBox {
                id: apDecoding
                objectName: "apDecodingCheck"
                text: "AP decoding (dig out weak replies to my calls)"
                ToolTip.visible: hovered
                ToolTip.text: "While calling or CQing, also tries decoding with the known callsigns "
                              + "filled in. Decodes found this way are marked AP."
            }
            CheckBox {
                id: ntpClockCheck
                objectName: "ntpClockCheck"
                text: "Check PC clock against an internet time server"
                ToolTip.visible: hovered
                ToolTip.text: "Every 15 minutes and after sleep, asks a time server (NTP) how far off this "
                              + "computer's clock is. Without it, the clock is judged from decode DT only."
            }
            CheckBox {
                id: decodeLogCheck
                objectName: "decodeLogCheck"
                text: "Save all decodes and transmissions (ALL.TXT)"
                ToolTip.visible: hovered
                ToolTip.text: "Written in WSJT-X's ALL.TXT format; Station ▾ → Show log files."
            }
            CheckBox { id: distanceMiles; text: "Show distances in miles" }
            CheckBox { id: lotwUsers; text: "Mark LoTW users (weekly ARRL list)" }
            Label {
                visible: lotwUsers.checked
                text: appController.lotwStatus
                color: "#8f9cac"
                font.pixelSize: 11
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            CheckBox {
                id: clusterEnabled
                objectName: "dxClusterCheck"
                text: "DX cluster spots on the band spectrum"
                ToolTip.visible: hovered
                ToolTip.text: "Logs in to a DX cluster node with your callsign and shows the last half hour of "
                              + "spots on the radio's band spectrum (CW and RTTY). Nothing is posted to the cluster."
            }
            RowLayout {
                Layout.fillWidth: true
                enabled: clusterEnabled.checked
                TextField {
                    id: clusterHost
                    objectName: "dxClusterHost"
                    Layout.fillWidth: true
                    placeholderText: "dxc.example.net (cluster node)"
                }
                SpinBox {
                    id: clusterPort
                    objectName: "dxClusterPort"
                    from: 1
                    to: 65535
                    value: 7300
                    editable: true
                    Layout.preferredWidth: 105
                    textFromValue: function(value) { return String(value) }
                    valueFromText: function(text) { return parseInt(text) }
                }
            }
            Label {
                visible: clusterEnabled.checked
                text: appController.dxClusterStatus
                color: "#8f9cac"
                font.pixelSize: 11
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Label { text: "Sound alert when decoding"; color: "#aeb9c6" }
            CheckBox { id: alertNewDxcc; text: "New DXCC on band/mode" }
            CheckBox { id: alertNewGrid; text: "New grid on band/mode" }
            CheckBox { id: alertWatched; text: "Watched callsigns (Decode highlights)" }
            CheckBox { id: pskReporter; text: "Report decodes to PSK Reporter" }
            CheckBox {
                id: heardMeCheck
                objectName: "heardMeCheck"
                text: "Mark stations that heard me (PSK Reporter)"
                ToolTip.visible: hovered
                ToolTip.text: "After you transmit, looks up your callsign on PSK Reporter every five minutes. "
                              + "Dot: green 0 dB or better, yellow -10 to -1, orange below -10, grey no strength given. "
                              + "Many stations send no reports, so no dot does not mean you were not heard."
            }
            Label {
                text: "Alerts play on the computer's default output, never on the radio's USB audio and never while transmitting. "
                      + "PSK Reporter receives your callsign, grid and decoded stations every five minutes."
                color: "#8f9cac"
                font.pixelSize: 11
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Label {
                text: "Station identity and WSJT-X reporting settings are stored locally."
                color: "#8f9cac"
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }
        }
    }

    Dialog {
        id: aboutDialog
        objectName: "aboutDialog"
        title: "About shDigital"
        modal: true
        anchors.centerIn: parent
        width: Math.min(640, window.width - 40)
        height: Math.min(600, window.height - 40)
        standardButtons: Dialog.Close
        ColumnLayout {
            anchors.fill: parent
            Label { text: "shDigital " + Qt.application.version; font.bold: true; font.pixelSize: 18 }
            Label {
                text: "© 2026 Michael Morgan, AA5SH. Free software under the GNU GPL, version 3 or later, "
                      + "with no warranty. FT8 and FT4 decoding is based on WSJT-X, © 2001-2026 Joe Taylor, K1JT, "
                      + "and the WSJT Development Group."
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Label {
                text: '<a href="https://github.com/aa5sh/shDigital">github.com/aa5sh/shDigital</a>'
                linkColor: "#65c7e8"
                onLinkActivated: link => Qt.openUrlExternally(link)
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                TextArea {
                    objectName: "aboutNotice"
                    readOnly: true
                    wrapMode: TextEdit.Wrap
                    font.family: fixedFontFamily
                    font.pixelSize: 11
                    text: appController.noticeText()
                }
            }
        }
    }
    Dialog {
        id: countryDialog
        objectName: "countryDialog"
        title: "Country database — Club Log"
        modal: true
        anchors.centerIn: parent
        width: Math.min(560, window.width - 40)
        standardButtons: Dialog.Close
        ColumnLayout {
            width: parent.width
            Label { text: appController.countries.status; wrapMode: Text.Wrap; Layout.fillWidth: true }
            RowLayout {
                Button {
                    text: appController.countries.updating ? "Downloading…" : "Download / update cty.xml"
                    enabled: !appController.countries.updating
                    onClicked: appController.countries.update()
                }
                Button { text: "Import XML / gzip…"; onClicked: countryImport.open() }
            }
            Label { text: "Country lookups run locally using cached Club Log data, including dated callsign exceptions. The bundled country list works offline before the first update."; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }
    FileDialog {
        id: countryImport
        title: "Import Club Log country data"
        nameFilters: ["Country data (*.xml *.gz)"]
        onAccepted: appController.countries.importFile(selectedFile)
    }
    Dialog {
        id: profileDialog
        objectName: "profileDialog"
        title: "Radio profiles"
        // FTX-1 is USB only; the IC-705 can be Network or USB.
        readonly property bool usbPath: profileTransport.currentText !== "Network"
        modal: true
        anchors.centerIn: parent
        width: Math.min(600, window.width - 40)
        height: Math.min(650, window.height - 40)
        standardButtons: Dialog.Close
        property var editing: ({})
        function refreshDevices() {
            profileSerialDevices.model = appController.catPorts()
            profileSerialDevices.currentIndex = profileSerialDevices.model.findIndex(function(port) {
                return port.id === profileSerial.text
            })
            profileInputDevices.model = appController.usbAudioInputs()
            profileOutputDevices.model = appController.usbAudioOutputs()
            // Show the saved device, or none: never a first entry that is not saved.
            profileInputDevices.currentIndex = profileInputDevices.model.findIndex(function(device) {
                return device.id === profileAudioIn.text
            })
            profileOutputDevices.currentIndex = profileOutputDevices.model.findIndex(function(device) {
                return device.id === profileAudioOut.text
            })
        }
        function edit(profile) {
            editing = profile
            profileName.text = profile.name || ""
            profileType.currentIndex = Math.max(0, profileType.model.indexOf(profile.radioType || "Elecraft K4"))
            profileTransport.currentIndex = Math.max(0, profileTransport.model.indexOf(profile.connectionMethod || "Network"))
            profileHost.text = profile.host || ""
            profilePort.value = profile.port || (profile.radioType === "Icom IC-705" ? 50001 : 9205)
            profilePassword.text = profile.password || ""
            profileUsername.text = profile.username || ""
            profileSerial.text = profile.serialPort || ""
            profileBaud.value = profile.baudRate || (profile.radioType === "Icom IC-705" ? 115200 : 38400)
            profileAudioIn.text = profile.audioInput || ""
            profileAudioOut.text = profile.audioOutput || ""
            profileOutputLatency.value = profile.outputLatencyMs || 0
            refreshDevices()
        }
        onAboutToShow: edit(appController.stationStore.activeProfile)
        ScrollView {
            anchors.fill: parent
            contentWidth: availableWidth
            ColumnLayout {
                width: parent.width
                spacing: 8
                ComboBox {
                    Layout.fillWidth: true
                    model: appController.stationStore.profiles
                    textRole: "name"
                    onActivated: function(index) { profileDialog.edit(appController.stationStore.profiles[index]) }
                }
                Label { text: appController.stationStore.status; wrapMode: Text.Wrap; Layout.fillWidth: true }
                Label { text: "Name" }
                TextField { id: profileName; Layout.fillWidth: true }
                RowLayout {
                    ComboBox { id: profileType; model: ["Elecraft K4", "Icom IC-705", "Yaesu FTX-1"]; Layout.fillWidth: true
                        onActivated: {
                            if (currentText === "Icom IC-705" && profilePort.value === 9205) profilePort.value = 50001
                            else if (currentText === "Elecraft K4" && profilePort.value === 50001) profilePort.value = 9205
                        }
                    }
                    ComboBox { id: profileTransport; Layout.fillWidth: true
                        objectName: "profileTransport"
                        model: profileType.currentText === "Yaesu FTX-1" ? ["Serial CAT + USB audio"]
                             : profileType.currentText === "Icom IC-705" ? ["Network", "USB (CI-V + USB audio)"] : ["Network"]
                        onActivated: {
                            // The IC-705's USB CI-V port runs at 115200 by default.
                            if (profileType.currentText === "Icom IC-705" && currentText !== "Network" && profileBaud.value === 38400)
                                profileBaud.value = 115200
                        }
                    }
                }
                Label { text: "Host / port"; visible: profileTransport.currentText === "Network" }
                RowLayout {
                    visible: profileTransport.currentText === "Network"
                    TextField { id: profileHost; Layout.fillWidth: true; placeholderText: "Radio IP address" }
                    SpinBox { id: profilePort; from: 1; to: 65535; editable: true; value: 9205 }
                }
                TextField { id: profileUsername; visible: profileTransport.currentText === "Network"; placeholderText: "Network username (required for IC-705)"; Layout.fillWidth: true }
                Label { text: "Password (saved in the system keychain)"; visible: profileTransport.currentText === "Network" }
                TextField { id: profilePassword; visible: profileTransport.currentText === "Network"; echoMode: TextInput.Password; Layout.fillWidth: true }
                Label { text: "FTX-1 USB Audio/CAT · Enhanced CAT-1 · firmware 1.08+"; visible: profileType.currentText === "Yaesu FTX-1" }
                Label {
                    text: "IC-705 USB · CI-V on USB port 1 · set DATA MOD to USB on the radio"
                    visible: profileType.currentText === "Icom IC-705" && profileDialog.usbPath
                    wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                ComboBox {
                    visible: profileDialog.usbPath
                    Layout.fillWidth: true
                    id: profileSerialDevices
                    model: []; textRole: "name"
                    popup.onAboutToShow: {
                        profileSerialDevices.model = appController.catPorts()
                        profileSerialDevices.currentIndex = profileSerialDevices.model.findIndex(function(port) {
                            return port.id === profileSerial.text
                        })
                    }
                    onActivated: function(index) { profileSerial.text = model[index].id }
                }
                RowLayout {
                    visible: profileDialog.usbPath
                    TextField { id: profileSerial; placeholderText: "/dev/… or COM port"; Layout.fillWidth: true }
                    SpinBox { id: profileBaud; from: 1200; to: 921600; stepSize: 1200; editable: true; value: 38400 }
                }
                ComboBox {
                    visible: profileDialog.usbPath
                    Layout.fillWidth: true
                    id: profileInputDevices
                    model: appController.usbAudioInputs(); textRole: "name"
                    onActivated: function(index) { profileAudioIn.text = model[index].id }
                }
                TextField { id: profileAudioIn; visible: profileDialog.usbPath; placeholderText: "Saved USB input device ID (select above)"; Layout.fillWidth: true }
                Label { text: "USB transmit output (optional for receive)"; visible: profileDialog.usbPath }
                ComboBox {
                    visible: profileDialog.usbPath
                    Layout.fillWidth: true
                    id: profileOutputDevices
                    objectName: "profileOutputDevices"
                    model: appController.usbAudioOutputs(); textRole: "name"
                    onActivated: function(index) { profileAudioOut.text = model[index].id }
                }
                TextField { id: profileAudioOut; visible: profileDialog.usbPath; placeholderText: "Saved USB output device ID"; Layout.fillWidth: true }
                RowLayout {
                    visible: profileDialog.usbPath
                    Label { text: "Output latency estimate (ms)" }
                    SpinBox { id: profileOutputLatency; from: 0; to: 500; editable: true }
                }
                Label { text: "K4 and IC-705 Network support RX/TX. IC-705 USB: CI-V on USB port 1 (CI-V Address A4), TX needs USB-D and MENU › SET › Connectors › MOD Input › DATA MOD = USB; TX audio goes to both USB channels. FTX-1: Main RX channel 1, Sub RX channel 2; only one HF receiver. TX requires MODE DATA source USB and DATA SHIFT 1500 Hz; TX audio is sent on the left channel. Start with low TX audio; verify output latency on hardware. Disable RTS/DTR PTT and VOX on the radio. Profiles switch without restarting."; wrapMode: Text.Wrap; Layout.fillWidth: true }
                RowLayout {
                    objectName: "profileLockedNotice"
                    visible: !appController.profileEditable
                    Layout.fillWidth: true
                    // Disconnecting keeps the edits made above.
                    Label { text: "Profiles can't be saved while connected."; color: "#ffb35c"; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    Button { text: "Disconnect to save"; onClicked: appController.disconnectK4() }
                }
                RowLayout {
                    Button { text: "New"; enabled: appController.profileEditable; onClicked: profileDialog.edit({}) }
                    Button {
                        text: "Save / use"
                        enabled: appController.profileEditable
                        onClicked: {
                            const profile = Object.assign({}, profileDialog.editing, {
                                name: profileName.text, radioType: profileType.currentText,
                                adapterId: profileType.currentText === "Elecraft K4" ? "elecraft.k4" : profileType.currentText === "Icom IC-705" ? "icom.ic705" : "yaesu.ftx1",
                                pathId: profileDialog.usbPath ? "usb-audio-cat" : "network",
                                connectionMethod: profileTransport.currentText, host: profileHost.text,
                                port: profilePort.value, password: profilePassword.text, username: profileUsername.text,
                                serialPort: profileSerial.text, baudRate: profileBaud.value,
                                audioInput: profileAudioIn.text, audioOutput: profileAudioOut.text,
                                // FTX-1 TX audio is always the left channel; the IC-705 USB session sends both.
                                outputChannel: 0, outputLatencyMs: profileOutputLatency.value })
                            if (appController.saveRadioProfile(profile).length) profileDialog.close()
                        }
                    }
                    Button { text: "Delete"; enabled: appController.profileEditable && !!profileDialog.editing.id && appController.stationStore.profiles.length > 1; onClicked: { if (appController.deleteRadioProfile(profileDialog.editing.id)) profileDialog.edit(appController.stationStore.activeProfile) } }
                }
            }
        }
    }
    Dialog {
        id: qrzDialog
        objectName: "qrzDialog"
        title: "QRZ XML lookup"
        modal: true
        anchors.centerIn: parent
        width: Math.min(400, window.width - 40)
        standardButtons: Dialog.Cancel
        onOpened: {
            qrzEnabled.checked = appController.stationStore.qrzEnabled
            qrzUser.text = appController.stationStore.qrzUsername
            qrzPassword.clear()
        }
        onClosed: qrzPassword.clear()
        ColumnLayout {
            width: parent.width
            CheckBox { id: qrzEnabled; text: "Look up saved contacts with QRZ" }
            TextField { id: qrzUser; placeholderText: "QRZ username"; Layout.fillWidth: true }
            TextField {
                id: qrzPassword
                placeholderText: appController.stationStore.qrzEnabled ? "Enter to replace password" : "QRZ password"
                echoMode: TextInput.Password
                inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                enabled: qrzEnabled.checked
                Layout.fillWidth: true
            }
            Label {
                text: "Requires a QRZ XML subscription for full details. Your password is stored in the system keychain."
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Label { text: appController.stationStore.qrzStatus; wrapMode: Text.WordWrap; Layout.fillWidth: true }
            Button {
                text: "Save"
                onClicked: {
                    if (appController.stationStore.configureQrz(qrzEnabled.checked, qrzUser.text, qrzPassword.text))
                        qrzDialog.close()
                }
            }
        }
    }
    Dialog {
        id: qrzLogbookDialog
        objectName: "qrzLogbookDialog"
        title: "QRZ Logbook"
        modal: true
        anchors.centerIn: parent
        width: Math.min(460, window.width - 40)
        standardButtons: Dialog.Close
        readonly property var book: appController.stationStore.qrzLogbook
        onOpened: { qrzBookAuto.checked = book.hasKey ? book.autoUpload : true; qrzBookKey.clear() }
        onClosed: qrzBookKey.clear()
        ColumnLayout {
            width: parent.width
            TextField {
                id: qrzBookKey
                placeholderText: qrzLogbookDialog.book.hasKey ? "Key saved; enter to replace it" : "QRZ logbook API key"
                echoMode: TextInput.Password
                inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                Layout.fillWidth: true
            }
            CheckBox { id: qrzBookAuto; text: "Upload new QSOs automatically" }
            Label {
                text: "Copy the key from your logbook's settings on QRZ.com. It needs a QRZ subscription and is stored in the system keychain. Each QRZ logbook takes one callsign."
                wrapMode: Text.WordWrap
                color: "#8f9cac"
                Layout.fillWidth: true
            }
            RowLayout {
                Button { text: "Save"; onClicked: if (qrzLogbookDialog.book.configure(qrzBookAuto.checked, qrzBookKey.text)) qrzBookKey.clear() }
                Button { text: "Remove key"; visible: qrzLogbookDialog.book.hasKey; onClicked: qrzLogbookDialog.book.removeKey() }
            }
            Label { text: qrzLogbookDialog.book.status; visible: text.length > 0; wrapMode: Text.Wrap; Layout.fillWidth: true }
            Label {
                text: qrzLogbookDialog.book.waiting + " waiting to upload · " + qrzLogbookDialog.book.refused + " not accepted"
                visible: qrzLogbookDialog.book.waiting + qrzLogbookDialog.book.refused > 0
                Layout.fillWidth: true
            }
            Label {
                text: qrzLogbookDialog.book.refusedText
                textFormat: Text.PlainText
                visible: text.length > 0
                color: "#f0b35a"
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Flow {
                visible: qrzLogbookDialog.book.hasKey
                spacing: 6
                Layout.fillWidth: true
                Button {
                    text: qrzLogbookDialog.book.downloading ? "Cancel download" : "Download QRZ log…"
                    onClicked: {
                        if (qrzLogbookDialog.book.downloading) qrzLogbookDialog.book.cancelDownload()
                        else if (window.tabletWindow) qrzLogbookDialog.book.download()
                        else qrzDownload.open()
                    }
                }
                Button { text: "Upload whole log…"; onClicked: qrzUploadAllConfirm.open() }
                Button {
                    text: "Retry uploads"
                    visible: qrzLogbookDialog.book.waiting + qrzLogbookDialog.book.refused > 0
                    onClicked: qrzLogbookDialog.book.retry()
                }
            }
        }
    }
    Dialog {
        id: qrzUploadAllConfirm
        title: "Upload the whole log to QRZ?"
        width: Math.min(400, window.width - 40)
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Yes | Dialog.No
        contentItem: Label {
            text: "Every QSO not uploaded yet is sent, including imported ones. Contacts QRZ already has are left as they are. A large log takes a while; uploading continues in the background."
            wrapMode: Text.WordWrap
        }
        onAccepted: appController.stationStore.qrzLogbook.uploadAll()
    }
    FileDialog {
        id: qrzDownload
        title: "Save QRZ logbook"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "adi"
        nameFilters: ["ADIF log (*.adi *.adif)"]
        onAccepted: appController.stationStore.qrzLogbook.download(selectedFile)
    }
    Dialog {
        id: logbookDialog
        objectName: "logbookDialog"
        title: "QSO logbook"
        modal: true
        anchors.centerIn: parent
        width: Math.min(940, window.width - 40)
        height: Math.min(600, window.height - 40)
        standardButtons: Dialog.Close
        ColumnLayout {
            anchors.fill: parent
            RowLayout {
                TextField { id: logFilter; placeholderText: "Filter callsign / name / country / mode"; Layout.fillWidth: true }
                Button { text: "New QSO"; onClicked: logEditor.openEntry({stationCall: appController.stationCallsign, stationGrid: appController.stationGrid, mode: "FT8"}) }
                Button { text: "Import ADIF…"; onClicked: adifImport.open() }
                Button { text: "QRZ…"; onClicked: qrzLogbookDialog.open() }
                Button {
                    text: window.tabletWindow ? "Share ADIF…" : "Export ADIF…"
                    // iPadOS cannot save through the file dialog; use the share sheet.
                    onClicked: window.tabletWindow ? appController.stationStore.shareAdif() : adifExport.open()
                }
            }
            CheckBox { text: "Automatically log completed QSOs"; checked: appController.stationStore.autoLog; onToggled: appController.stationStore.autoLog = checked }
            Label { text: appController.stationStore.status; Layout.fillWidth: true; wrapMode: Text.Wrap }
            Label {
                text: appController.stationStore.qrzStatus
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
            }
            Label {
                text: appController.stationStore.qrzLogbook.status
                visible: text.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
            }
            Label { text: "Latest 1,000 QSOs shown; ADIF export includes the entire logbook."; color: "#8f9cac" }
            ListView {
                id: logList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: appController.stationStore.logEntries
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    property bool matches: [modelData.call, modelData.name, modelData.country, modelData.mode].join(" ").toUpperCase().includes(logFilter.text.toUpperCase())
                    width: logList.width
                    height: matches ? 42 : 0
                    visible: matches
                    color: index % 2 ? "#17212b" : "#202a36"
                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 4
                        Label { text: new Date(modelData.started).toISOString().replace("T", " ").slice(0, 19); font.family: fixedFontFamily; font.pixelSize: 11 }
                        Label { text: modelData.call; font.bold: true; Layout.preferredWidth: 100 }
                        Label { text: modelData.mode + " " + (modelData.band || ""); Layout.preferredWidth: 70 }
                        Label { text: (modelData.reportSent || "—") + " / " + (modelData.reportReceived || "—"); Layout.preferredWidth: 70 }
                        Label { text: [modelData.name, modelData.country].filter(Boolean).join(" · "); Layout.fillWidth: true; elide: Text.ElideRight }
                        Button { text: "Edit"; onClicked: logEditor.openEntry(modelData) }
                    }
                }
            }
        }
    }
    FileDialog {
        id: adifImport
        title: "Import ADIF log"
        nameFilters: ["ADIF log (*.adi *.adif)", "All files (*)"]
        onAccepted: appController.importAdifLog(selectedFile)
    }
    FileDialog {
        id: adifExport
        title: "Export QSO logbook"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "adi"
        nameFilters: ["ADIF log (*.adi *.adif)"]
        onAccepted: appController.stationStore.exportAdif(selectedFile)
    }
    Dialog {
        id: deleteQsoConfirm
        title: "Delete QSO?"
        width: Math.min(400, window.width - 40)
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Yes | Dialog.No
        contentItem: Label { text: "Delete the logged contact with " + logCall.text + "?" }
        onAccepted: { if (appController.stationStore.deleteQso(logEditor.entry.id)) logEditor.close() }
    }
    Dialog {
        id: logEditor
        objectName: "logEditor"
        title: "Log QSO"
        modal: true
        anchors.centerIn: parent
        width: Math.min(600, window.width - 40)
        height: Math.min(650, window.height - 40)
        standardButtons: Dialog.Cancel
        property var entry: ({})
        function openEntry(value) {
            entry = Object.assign({}, value)
            logCall.text = value.call || ""
            logGrid.text = value.grid || ""
            logName.text = value.name || ""
            logEmail.text = value.email || ""
            logQth.text = value.qth || ""
            logMyCall.text = value.stationCall || appController.stationCallsign
            logMyGrid.text = value.stationGrid || appController.stationGrid
            // Imported QSOs can have modes this app does not operate, such as SSB.
            logMode.model = logMode.modes.includes(value.mode) || !value.mode ? logMode.modes : logMode.modes.concat(value.mode)
            logMode.currentIndex = Math.max(0, logMode.model.indexOf(value.mode))
            logFrequency.text = value.frequencyHz ? (value.frequencyHz / 1000000).toFixed(6) : ""
            logStart.text = new Date(value.started || Date.now()).toISOString()
            logEnd.text = new Date(value.ended || Date.now()).toISOString()
            logSent.text = value.reportSent || ""
            logReceived.text = value.reportReceived || ""
            logPower.text = value.powerWatts || ""
            logNotes.text = value.notes || ""
            open()
        }
        ScrollView {
            anchors.fill: parent
            contentWidth: availableWidth
            ColumnLayout {
                width: parent.width
                Label { text: appController.stationStore.status; wrapMode: Text.Wrap; Layout.fillWidth: true }
                RowLayout {
                    TextField { id: logCall; placeholderText: "DX callsign"; Layout.fillWidth: true }
                    TextField { id: logGrid; placeholderText: "DX grid"; Layout.fillWidth: true }
                }
                Label {
                    property int countryRevision: appController.countries.revision
                    text: { const revision = countryRevision; return appController.countries.lookup(logCall.text, Date.parse(logStart.text) || 0).country || "Country unknown" }
                }
                TextField { id: logName; placeholderText: "Contact name"; Layout.fillWidth: true }
                TextField { id: logEmail; placeholderText: "Contact email"; Layout.fillWidth: true }
                TextField { id: logQth; placeholderText: "Contact town / city"; Layout.fillWidth: true }
                RowLayout {
                    ComboBox {
                        id: logMode
                        objectName: "logMode"
                        readonly property var modes: ["FT8", "FT4", "FT2", "CW", "RTTY"]
                        model: modes
                    }
                    TextField { id: logFrequency; placeholderText: "Frequency MHz"; Layout.fillWidth: true }
                    TextField { id: logPower; placeholderText: "Power W"; Layout.preferredWidth: 100 }
                }
                Label { text: "UTC start / end (ISO format with Z)" }
                TextField { id: logStart; Layout.fillWidth: true }
                TextField { id: logEnd; Layout.fillWidth: true }
                RowLayout {
                    TextField { id: logSent; placeholderText: "Report sent"; Layout.fillWidth: true }
                    TextField { id: logReceived; placeholderText: "Report received"; Layout.fillWidth: true }
                }
                RowLayout {
                    TextField { id: logMyCall; placeholderText: "My callsign"; Layout.fillWidth: true }
                    TextField { id: logMyGrid; placeholderText: "My grid"; Layout.fillWidth: true }
                }
                TextField { id: logNotes; placeholderText: "Notes"; Layout.fillWidth: true }
                Button { text: "Delete QSO…"; visible: !!logEditor.entry.id; onClicked: deleteQsoConfirm.open() }
                Button {
                    text: "Save QSO"
                    onClicked: {
                        const value = Object.assign({}, logEditor.entry, { call: logCall.text,
                            mode: logMode.currentText, frequencyHz: Math.round(Number(logFrequency.text) * 1000000),
                            started: Date.parse(logStart.text), ended: Date.parse(logEnd.text),
                            reportSent: logSent.text, reportReceived: logReceived.text,
                            stationCall: logMyCall.text, stationGrid: logMyGrid.text.toUpperCase(),
                            powerWatts: Number(logPower.text), notes: logNotes.text })
                        const details = { name: logName.text.trim(), email: logEmail.text.trim(),
                            qth: logQth.text.trim(), grid: logGrid.text.trim().toUpperCase() }
                        for (const field of Object.keys(details)) {
                            if (!value.id || details[field] !== (logEditor.entry[field] || ""))
                                value[field] = details[field]
                            else
                                delete value[field]
                        }
                        if (appController.saveQsoLog(value)) logEditor.close()
                    }
                }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 8

        Frame {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            padding: 10
            background: Rectangle { color: "#171e27"; border.color: "#344150"; radius: 7 }
            RowLayout {
                anchors.fill: parent
                spacing: window.width < 1300 ? 4 : 8
                Label { Layout.preferredWidth: 100; Layout.minimumWidth: 0; visible: window.width >= 900; text: "shDigital"; font.bold: true; font.pixelSize: 20; color: "#65c7e8" }
                ComboBox {
                    Layout.preferredWidth: window.width < 800 ? 80 : 130
                    Layout.minimumWidth: 0
                    model: appController.stationStore.profiles
                    textRole: "name"
                    objectName: "radioProfileCombo"
                    currentIndex: {
                        const profiles = appController.stationStore.profiles
                        const id = appController.stationStore.activeProfile.id
                        return profiles.findIndex(function(profile) { return profile.id === id })
                    }
                    onActivated: function(index) {
                        const id = appController.stationStore.profiles[index].id
                        window.saveCurrentLayout()
                        appController.selectRadioProfile(id)
                    }
                }
                Button {
                    id: connectButton
                    Layout.preferredWidth: window.width < 800 ? 80 : 100
                    Layout.minimumWidth: 0
                    font.pixelSize: window.width < 800 ? 11 : 13
                    text: appController.connected ? "Disconnect" : "Connect RX"
                    onClicked: {
                        if (appController.connected) appController.disconnectK4()
                        else appController.connectRadio()
                    }
                }
                ComboBox {
                    objectName: "operatingStyleCombo"
                    visible: window.width >= 900
                    Layout.minimumWidth: 0
                    Layout.preferredWidth: window.width < 800 ? 88 : 104
                    model: ["Normal", "Hound"]
                    currentIndex: appController.houndMode ? 1 : 0
                    onActivated: appController.setHoundMode(currentIndex === 1)
                    ToolTip.visible: hovered
                    ToolTip.text: "Conventional FT8 Hound only (no SuperFox). Select FT8, tune the announced dial, then click a fresh Fox decode to call."
                }
                Button {
                    visible: appController.transmitSupported && !appController.houndMode
                    objectName: "clearTxButton"
                    Layout.preferredWidth: window.width < 800 ? 58 : 72
                    Layout.minimumWidth: 0
                    font.pixelSize: window.width < 800 ? 11 : 13
                    text: "Clear TX"
                    enabled: appController.connected && !appController.txPreviewRunning
                    onClicked: appController.moveToClearFrequency()
                    ToolTip.visible: hovered
                    ToolTip.text: "Move Main TX to the nearest spot with no stations heard in the last minute"
                }
                Button {
                    visible: appController.transmitSupported && !appController.houndMode
                    objectName: "callCqButton"
                    Layout.preferredWidth: window.width < 800 ? 72 : 90
                    Layout.minimumWidth: 0
                    font.pixelSize: window.width < 800 ? 11 : 13
                    text: appController.contest === 1 ? "CQ FD" : appController.contest === 2 ? "CQ RU" : "Call CQ"
                    checkable: true
                    checked: appController.callingCq
                    enabled: appController.connected && !appController.routeTestRunning
                             && (!appController.txPreviewRunning || appController.callingCq)
                    onClicked: appController.callCq()
                    ToolTip.visible: hovered
                    ToolTip.text: "Call CQ on Main; answer callers and resume CQ after each completed QSO"
                }
                Button {
                    visible: appController.transmitSupported && !appController.houndMode
                    objectName: "autoReplyButton"
                    Layout.preferredWidth: window.width < 800 ? 75 : 100
                    Layout.minimumWidth: 0
                    font.pixelSize: window.width < 800 ? 11 : 13
                    text: "Auto Reply"
                    checkable: true
                    checked: appController.autoReply
                    enabled: appController.connected && !appController.routeTestRunning
                    onClicked: appController.toggleAutoReply()
                    ToolTip.visible: hovered
                    ToolTip.text: "Answer the strongest eligible CQ on Main when idle; skip stations logged today (UTC) on this band/mode and try each station once per session"
                }
                Button {
                    visible: appController.transmitSupported
                    text: "HALT TX"
                    Layout.preferredWidth: window.width < 800 ? 70 : 90
                    Layout.minimumWidth: 0
                    font.pixelSize: window.width < 800 ? 11 : 13
                    enabled: appController.callingCq || appController.autoReply || appController.replyListening
                             || appController.transmitRequested || appController.txPreviewRunning || appController.txSafetyArmed
                    palette.button: "#7a252b"
                    onClicked: appController.haltTx()
                }
                Item { Layout.fillWidth: true }
                Rectangle {
                    Layout.preferredWidth: 9
                    Layout.preferredHeight: 9
                    radius: 5
                    color: appController.connected ? "#4bd38a" :
                           appController.connectionState === "Error" ? "#ef6b73" : "#d6a84b"
                }
                Label { Layout.minimumWidth: implicitWidth; visible: window.width >= 1000; text: appController.connectionState; font.bold: true }
                CheckBox {
                    visible: appController.supportsSubReceiver
                    Layout.minimumWidth: 0
                    Layout.preferredWidth: window.width < 800 ? 55 : 90
                    text: window.width < 800 ? "Sub" : "Sub RX"
                    font.pixelSize: window.width < 800 ? 11 : 13
                    checked: appController.subEnabled
                    onToggled: appController.subEnabled = checked
                }
                ToolButton {
                    objectName: "stationMenuButton"
                    text: window.width < 800 ? "☰" : "Station ▾"
                    Layout.preferredWidth: window.width < 800 ? 32 : 90
                    Layout.minimumWidth: 0
                    ToolTip.visible: hovered
                    ToolTip.text: "Station menu"
                    onClicked: stationMenu.open()
                    Menu {
                        id: stationMenu
                        MenuItem { text: "Log QSO…"; onTriggered: logEditor.openEntry(appController.qsoLogDraft) }
                        MenuItem { text: "Logbook…"; onTriggered: logbookDialog.open() }
                        MenuItem { text: "QRZ XML lookup…"; onTriggered: qrzDialog.open() }
                        MenuItem { text: "QRZ Logbook…"; onTriggered: qrzLogbookDialog.open() }
                        MenuItem { text: "Radio profiles…"; onTriggered: { window.saveCurrentLayout(); profileDialog.open() } }
                        MenuItem { text: "Countries / Club Log…"; onTriggered: countryDialog.open() }
                        MenuItem {
                            text: "Unworked today: CQ / RR73 / 73"
                            checkable: true
                            checked: appController.mainDecodes.unworkedOnly
                            onTriggered: {
                                appController.mainDecodes.unworkedOnly = checked
                                appController.subDecodes.unworkedOnly = checked
                            }
                        }
                        MenuItem { text: "Decode highlights…"; onTriggered: highlightDialog.open() }
                        MenuItem { text: "Station settings…"; onTriggered: settingsDialog.open() }
                        MenuItem { text: "Show log files"; onTriggered: appController.openLogFolder() }
                        Menu {
                            title: "Operating mode"
                            MenuItem {
                                text: "Normal FT8 / FT4 / FT2"
                                checkable: true
                                checked: !appController.houndMode
                                onTriggered: appController.setHoundMode(false)
                            }
                            MenuItem {
                                text: "Hound · conventional FT8"
                                checkable: true
                                checked: appController.houndMode
                                onTriggered: appController.setHoundMode(true)
                            }
                        }
                        MenuSeparator {}
                        MenuItem { text: "Clear decodes"; onTriggered: appController.clearDecodes() }
                        MenuItem { text: "About shDigital…"; onTriggered: aboutDialog.open() }
                    }
                }
            }
        }

        Label {
            visible: appController.errorText.length > 0
            text: appController.errorText
            color: "#ff858c"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }

        Rectangle {
            visible: appController.foxSuggestion.length > 0
            Layout.fillWidth: true
            implicitHeight: foxRow.implicitHeight + 12
            radius: 6
            color: "#3a3418"
            border.color: "#e8c547"
            RowLayout {
                id: foxRow
                anchors.fill: parent
                anchors.margins: 6
                spacing: 8
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: "#f5e3a0"
                    text: appController.foxSuggestion + " is running Fox/Hound (DXpedition) mode. "
                          + "Normal-mode calls go unanswered; switch to Hound to work it."
                }
                Button { text: "Switch to Hound"; onClicked: appController.acceptFoxSuggestion() }
                Button { text: "Not now"; flat: true; onClicked: appController.dismissFoxSuggestion() }
            }
        }

        SplitView {
            id: receiverSplit
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: width >= 820 ? Qt.Horizontal : Qt.Vertical
            ReceiverPane {
                id: mainPane
                SplitView.preferredWidth: receiverSplit.width * window.receiverFraction
                SplitView.minimumWidth: 280
                SplitView.fillWidth: !appController.subEnabled
                SplitView.preferredHeight: receiverSplit.height / 2
                SplitView.minimumHeight: 205
                receiverName: "MAIN / VFO A"
                mainReceiver: true
                accentColor: "#65c7e8"
                dialFrequency: appController.mainFrequency
                decodeModel: appController.mainDecodes
                modeControl: mainModeHolder
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 205
            }
            ReceiverPane {
                SplitView.fillWidth: true
                SplitView.fillHeight: true
                SplitView.minimumWidth: 280
                SplitView.minimumHeight: 205
                visible: appController.subEnabled
                receiverName: "SUB / VFO B"
                mainReceiver: false
                accentColor: "#66d19e"
                dialFrequency: appController.subFrequency
                decodeModel: appController.subDecodes
                modeControl: subModeHolder
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 205
            }
        }

        Flow {
            objectName: "callersStrip"
            Layout.fillWidth: true
            visible: appController.callers.length > 0
            spacing: 6
            Label {
                text: appController.callingCq || appController.workNextCaller ? "Calling you (next: " + ["first to call", "strongest", "new DXCC first"][appController.callerPolicy] + "):"
                                              : "Calling you:"
                color: "#e0b25a"
                font.pixelSize: 11
                font.bold: true
                height: 24
                verticalAlignment: Text.AlignVCenter
            }
            Repeater {
                model: appController.callers
                delegate: Button {
                    required property var modelData
                    height: 24
                    font.pixelSize: 11
                    font.family: fixedFontFamily
                    text: modelData.call + " " + (modelData.snr >= 0 ? "+" : "") + modelData.snr
                          + (modelData.newDxcc ? " ★" : "") + (modelData.workedToday ? " (dupe)" : "")
                    palette.button: modelData.newDxcc ? "#594420" : modelData.workedToday ? "#2a2f36" : "#263241"
                    enabled: appController.transmitSupported && appController.connected
                    onClicked: appController.workCaller(modelData.call)
                    ToolTip.visible: hovered
                    ToolTip.text: modelData.message + (modelData.country.length ? " · " + modelData.country : "")
                                  + (modelData.grid.length ? " · " + modelData.grid : "")
                                  + (modelData.distanceKm >= 0 ? " · " + window.formatDistance(modelData.distanceKm) : "")
                                  + " · heard " + modelData.ageSeconds + " s ago · click to answer"
                }
            }
        }

        Frame {
            Layout.fillWidth: true
            padding: 8
            background: Rectangle { color: "#171e27"; border.color: "#344150"; radius: 7 }
            RowLayout {
                anchors.fill: parent
                spacing: 8
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 1
                    Label {
                        objectName: "ic705TxFeedback"
                        text: appController.txFeedbackStatus
                        visible: text.length > 0
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        color: "#aeb9c6"
                        font.pixelSize: 11
                    }
                    Label {
                        text: appController.decodeSelected
                              ? appController.selectedReceiver + " · " + appController.selectedTarget
                                + (appController.selectedCountry.length ? " · " + appController.selectedCountry : "")
                              : "Click a station to reply"
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        color: appController.decodeSelected ? "#65c7e8" : "#8f9cac"
                        font.bold: true
                    }
                    Label {
                        objectName: "selectedWorkedNote"
                        visible: text.length > 0
                        text: appController.selectedWorkedNote
                        color: "#e0b25a"
                        font.pixelSize: 11
                        font.bold: true
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                    Label {
                        text: appController.decodeSelected
                              ? appController.selectedMessage + " | TX " + appController.selectedAudioFrequency
                              : (window.tabletWindow ? "Press and hold the waterfall to set held TX audio"
                                                     : "Right-click the waterfall to set held TX audio")
                        color: "#aeb9c6"
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                        font.family: fixedFontFamily
                        font.pixelSize: 11
                    }
                }
                ComboBox {
                    id: qsoMessageCombo
                    visible: appController.decodeSelected && appController.transmitSupported
                    enabled: !appController.houndMode && appController.qsoMessageIndex !== 5 && appController.qsoMessages.length > 0
                             && !appController.txPreviewRunning
                    Layout.preferredWidth: Math.min(210, window.width * 0.28)
                    Layout.minimumWidth: 100
                    model: appController.houndMode ? [appController.selectedQsoMessage] : appController.qsoMessages
                    currentIndex: appController.houndMode || appController.qsoMessageIndex === 5 ? 0 : appController.qsoMessageIndex
                    font.family: fixedFontFamily
                    onActivated: function(index) { appController.setQsoMessageIndex(index) }
                    ToolTip.visible: hovered
                    ToolTip.text: appController.qsoMessageIndex === 5 ? "CQ at the red TX marker; even slots"
                                  : "Selecting a message stops auto QSO until Transmit is pressed"
                }
                Button {
                    visible: !appController.houndMode && appController.decodeSelected && !appController.automaticQso
                             && !appController.callingCq && !appController.autoReply && appController.transmitSupported
                    text: appController.txWorkflowAction
                    enabled: !appController.routeTestRunning
                    onClicked: appController.startTxWorkflow()
                    ToolTip.visible: hovered
                    ToolTip.text: appController.txWorkflowStatus
                }
                Button {
                    visible: appController.txLevelTestAvailable && appController.transmitSupported
                    text: "Test TX level"
                    enabled: !appController.txPreviewRunning && !appController.automaticQso
                    onClicked: ic705CalibrationDialog.open()
                }
                Button {
                    visible: appController.decodeSelected
                    text: "Clear"
                    onClicked: appController.clearSelection()
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                text: "M " + appController.mainDecodes.periodCount
                      + (appController.subEnabled ? " / S " + appController.subDecodes.periodCount : "")
                      + (window.width >= 900 ? " · " + appController.decodeTiming : "")
                color: "#8f9cac"
                font.pixelSize: 11
                ToolTip.visible: decodeTimingHover.hovered
                ToolTip.text: appController.decodeTimingDetail + "\nCounts: latest decoded period\nRX packets " + appController.audioPackets
                              + " · Dropped " + appController.droppedPackets + " · Batches " + appController.decodeBatches
                              + " · Skipped decode periods " + appController.droppedDecodeWindows
                HoverHandler { id: decodeTimingHover }
            }
            Label {
                objectName: "clockStatus"
                text: appController.clockStatus
                color: appController.clockState === 3 ? "#ff858c" : appController.clockState === 2 ? "#e0b25a" : "#8f9cac"
                font.bold: appController.clockState >= 2
                font.pixelSize: 11
                ToolTip.visible: clockHover.hovered
                ToolTip.text: "Median time offset (DT) of recent decodes, including radio audio latency. "
                              + "Above ±0.5 s check the PC clock; above ±2 s transmit is blocked."
                HoverHandler { id: clockHover }
            }
            Label {
                objectName: "automaticQsoStatus"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: appController.autoReply && !appController.automaticQso && !appController.transmitRequested
                      ? "Auto Reply · listening for CQ / RR73 / 73" : appController.qsoSequenceStatus
                color: "#d6a84b"
                font.pixelSize: 11
                elide: Text.ElideRight
                ToolTip.visible: qsoStatusHover.hovered
                ToolTip.text: text
                HoverHandler { id: qsoStatusHover }
            }
            Label {
                visible: appController.transmitSupported
                text: appController.txAlcStatus
                color: "#d6a84b"
                font.pixelSize: 11
                Layout.preferredWidth: window.width >= 900 ? 150 : 85
                elide: Text.ElideRight
                ToolTip.visible: audioStatusHover.hovered
                ToolTip.text: text
                HoverHandler { id: audioStatusHover }
            }
            SpinBox {
                visible: appController.transmitSupported
                from: 1
                to: 100
                value: appController.txAudioLevel
                editable: true
                enabled: !appController.txPreviewRunning || appController.ic705ManualLevelTest
                Layout.preferredWidth: 72
                onValueModified: appController.setTxAudioLevel(value)
                ToolTip.visible: hovered
                ToolTip.text: "Saved TX audio level percent; monitor ALC and SWR"
            }
            Label {
                objectName: "radioWorkflowStatus"
                text: appController.ic705LevelTestAvailable || !appController.transmitSupported
                      ? appController.txWorkflowStatus
                      : appController.routeTestRunning ? appController.routeTestStatus
                      : appController.txPreviewRunning ? appController.txPreviewStatus : appController.txWorkflowStatus
                color: appController.txPreviewRunning || appController.routeTestRunning ? "#d6a84b" : "#65c7e8"
                font.pixelSize: 11
                Layout.preferredWidth: Math.min(260, window.width * 0.22)
                Layout.minimumWidth: 0
                elide: Text.ElideRight
                ToolTip.visible: previewHover.hovered
                ToolTip.text: text
                HoverHandler { id: previewHover }
            }
        }
    }
}
