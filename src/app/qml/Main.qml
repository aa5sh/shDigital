// SPDX-License-Identifier: Apache-2.0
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
    minimumWidth: 680
    minimumHeight: 520
    visible: true
    title: "shDigital — K4 Dual Receive"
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
        id: waterfallSettings
        category: "Waterfall"
        property real mainGain: 0.0
        property real subGain: 0.0
        property real mainContrast: 1.0
        property real subContrast: 1.0
        property int mainCursorHz: 1500
        property int subCursorHz: 1500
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
        if (layout.width > 0) width = Math.max(minimumWidth, Math.min(layout.width, Screen.desktopAvailableWidth))
        if (layout.height > 0) height = Math.max(minimumHeight, Math.min(layout.height, Screen.desktopAvailableHeight))
        if (layout.x !== undefined) x = Math.max(Screen.virtualX, Math.min(layout.x, Screen.virtualX + Screen.desktopAvailableWidth - width))
        if (layout.y !== undefined) y = Math.max(Screen.virtualY, Math.min(layout.y, Screen.virtualY + Screen.desktopAvailableHeight - height))
        receiverFraction = Math.max(0.2, Math.min(0.8, layout.receiverFraction || 0.5))
        if (mainModeHolder.control) mainModeHolder.control.currentIndex = appController.savedMainMode === "FT4" ? 1 : 0
        if (subModeHolder.control) subModeHolder.control.currentIndex = appController.savedSubMode === "FT4" ? 1 : 0
        Qt.callLater(function() { mainPane.SplitView.preferredWidth = receiverSplit.width * receiverFraction })
        if (layout.maximized) showMaximized()
        else if (visibility === Window.Maximized) showNormal()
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
    function highlightColor(message) {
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
        title: "Test IC-705 transmit level"
        modal: true
        anchors.centerIn: parent
        width: Math.min(460, window.width - 40)
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: ic705AlcCeiling.currentIndex = Math.max(0, [10, 15, 20, 25].indexOf(appController.ic705AlcLimit))
        onAccepted: appController.startIC705Calibration([10, 15, 20, 25][ic705AlcCeiling.currentIndex], ic705AutoFind.checked)
        ColumnLayout {
            width: parent.width
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: "This transmits a test tone for up to 12 seconds on the current frequency. "
                      + "Use a dummy load or a clear frequency. Choose RF power on the radio (50% = 5 W). "
                      + "Automatic search uses 1% audio steps, then backs off and checks the lowest level where power stops rising. It saves the actual power reached. Manual testing holds a constant 1500 Hz tone and lets you adjust TX audio. HALT TX stops the test."
            }
            CheckBox { id: ic705AutoFind; text: "Find power plateau automatically"; checked: true }
            Label { text: "ALC ceiling (% of app meter reference)" }
            ComboBox {
                id: ic705AlcCeiling
                objectName: "ic705AlcCeiling"
                model: ["10%", "15%", "20%", "25%"]
                Layout.fillWidth: true
            }
            Label {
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
            Label { text: "Matches complete words/phrases. Rules apply to existing and new decodes. Needed entries are manual until logbook tracking is available."; wrapMode: Text.Wrap; Layout.fillWidth: true }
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

    component ReceiverPane: Frame {
        id: receiverPane
        objectName: mainReceiver ? "mainReceiverPane" : "subReceiverPane"
        required property string receiverName
        required property bool mainReceiver
        required property string accentColor
        required property string dialFrequency
        required property string radioMode
        required property var decodeModel
        required property var modeControl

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
                Layout.preferredHeight: 58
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
                        Label { text: receiverName; font.bold: true; font.pixelSize: 16 }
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
                                color: accentColor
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
                            property double slotMs: receiverMode.currentText === "FT4" ? 7500 : 15000
                            text: (Math.floor(window.utcNow / slotMs) % 2 === 0 ? "EVEN" : "ODD")
                                  + "  " + ((slotMs - window.utcNow % slotMs) / 1000).toFixed(1) + " s"
                            font.pixelSize: 10
                            color: "#aeb9c6"
                        }
                    }
                    ComboBox {
                        id: frequencyPreset
                        objectName: mainReceiver ? "mainFrequencyPreset" : "subFrequencyPreset"
                        Layout.preferredWidth: 116
                        model: receiverMode.currentText === "FT4" ? window.ft4Frequencies : window.ft8Frequencies
                        textRole: "label"
                        currentIndex: {
                            const mhz = parseFloat(dialFrequency)
                            for (let i = 0; i < model.length; ++i)
                                if (Math.abs(parseFloat(model[i].mhz) - mhz) < 0.0000005) return i
                            return -1
                        }
                        displayText: currentIndex < 0 ? "Dial…" : currentText
                        enabled: appController.connected
                        visible: receiverPane.width >= 520
                        onActivated: function(index) {
                            appController.tuneReceiver(mainReceiver, model[index].mhz)
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: "Common " + receiverMode.currentText + " dial frequencies"
                    }
                    Label {
                        objectName: mainReceiver ? "mainRadioOperationStatus" : "subRadioOperationStatus"
                        text: appController.radioOperationStatus
                        color: text === "TX" ? "#ef6b73" : "#aeb9c6"
                        font.pixelSize: 11
                    }
                    Label { text: "MD " + radioMode; color: "#8f9cac"; font.pixelSize: 11 }
                    ComboBox {
                        id: receiverMode
                        objectName: mainReceiver ? "mainDecodeMode" : "subDecodeMode"
                        Layout.preferredWidth: 82
                        model: ["FT8", "FT4"]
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
                        Component.onCompleted: {
                            modeControl.control = receiverMode
                            currentIndex = (mainReceiver ? appController.savedMainMode : appController.savedSubMode) === "FT4" ? 1 : 0
                        }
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
                    property int cursorHz: mainReceiver ? waterfallSettings.mainCursorHz : waterfallSettings.subCursorHz
                    x: Math.max(0, Math.min(parent.width - width, cursorHz * parent.width / 3000 - width / 2))
                    y: 12
                    width: 2
                    height: parent.height - 12
                    color: accentColor
                    opacity: 0.9
                    Label {
                        anchors.bottom: parent.bottom
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: parent.cursorHz + " Hz"
                        color: "white"
                        font.pixelSize: 9
                        style: Text.Outline
                        styleColor: "#07101c"
                    }
                }
                MouseArea {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.topMargin: 12
                    anchors.bottom: parent.bottom
                    cursorShape: Qt.CrossCursor
                    onClicked: function(mouse) {
                        const hz = window.waterfallFrequency(mouse.x, width)
                        if (mainReceiver) waterfallSettings.mainCursorHz = hz
                        else waterfallSettings.subCursorHz = hz
                    }
                    ToolTip.visible: containsMouse
                    ToolTip.text: "Click to set RX audio cursor"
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
                }
            }

            ListView {
                id: decodeList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: decodeModel
                boundsBehavior: Flickable.StopAtBounds
                onCountChanged: Qt.callLater(function() { positionViewAtEnd() })
                delegate: Rectangle {
                    required property int index
                    required property string utc
                    required property real snr
                    required property real deltaTime
                    required property real frequency
                    required property string messageText
                    required property bool isSelected
                    required property bool periodStart
                    required property string countryName
                    width: decodeList.width
                    height: 23
                    property string ruleColor: window.highlightColor(messageText)
                    color: ruleColor.length ? ruleColor : (index % 2 ? "#171e27" : "#1a222c")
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
                        Label { text: utc; Layout.preferredWidth: 72; font.family: fixedFontFamily; font.pixelSize: 11; color: "#cbd6e2" }
                        Label { text: snr.toFixed(0); Layout.preferredWidth: 30; font.family: fixedFontFamily; font.pixelSize: 11; color: "#cbd6e2" }
                        Label { text: deltaTime.toFixed(2); Layout.preferredWidth: 42; font.family: fixedFontFamily; font.pixelSize: 11; color: "#cbd6e2" }
                        Label { text: frequency.toFixed(0); Layout.preferredWidth: 50; font.family: fixedFontFamily; font.pixelSize: 11; color: "#cbd6e2" }
                        Label {
                            text: messageText
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.family: fixedFontFamily
                            font.pixelSize: 12
                            font.bold: true
                            color: "#f1f5f9"
                        }
                        Label {
                            text: countryName
                            color: "#b9cbd5"
                            font.pixelSize: 10
                            Layout.preferredWidth: Math.min(95, decodeList.width * 0.18)
                            elide: Text.ElideRight
                        }
                    }
                    ToolTip.visible: decodeHover.hovered && countryName.length > 0
                    ToolTip.text: countryName
                    HoverHandler { id: decodeHover }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: appController.selectDecode(mainReceiver, index)
                    }
                }
                Label {
                    anchors.centerIn: parent
                    visible: decodeList.count === 0
                    text: appController.connected ? "Listening for " + receiverName + "…" : "Connect to begin"
                    color: "#657384"
                }
            }
        }
    }

    QtObject { id: mainModeHolder; property var control: null }
    QtObject { id: subModeHolder; property var control: null }
    Connections {
        target: appController
        function onPasswordConsumed() { passwordField.text = appController.savedPassword }
        function onProfileChanged() {
            hostField.text = appController.savedHost
            portField.value = appController.savedPort
            passwordField.text = appController.savedPassword
            window.restoreProfile()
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
            callAttempts.value = appController.callAttempts
            settingsCallsign.forceActiveFocus()
        }
        onAccepted: {
            appController.setStationIdentity(settingsCallsign.text,
                                              settingsGrid.text)
            appController.setWsjtUdpSettings(udpEnabled.checked, udpHost.text,
                                             udpPort.value)
            appController.setCallAttempts(callAttempts.value)
        }
        background: Rectangle { color: "#171e27"; border.color: "#405063"; radius: 7 }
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
                text: "Send WSJT-X UDP messages"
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
            Label {
                text: "Station identity and WSJT-X reporting settings are stored locally."
                color: "#8f9cac"
                wrapMode: Text.Wrap
                Layout.fillWidth: true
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
        modal: true
        anchors.centerIn: parent
        width: Math.min(600, window.width - 40)
        height: Math.min(650, window.height - 40)
        standardButtons: Dialog.Close
        property var editing: ({})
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
            profileBaud.value = profile.baudRate || 38400
            profileAudioIn.text = profile.audioInput || ""
            profileAudioOut.text = profile.audioOutput || ""
        }
        onOpened: edit(appController.stationStore.activeProfile)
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
                    ComboBox { id: profileType; model: ["Elecraft K4", "Icom IC-705", "Yaesu", "FlexRadio", "Other"]; Layout.fillWidth: true
                        onActivated: {
                            if (currentText === "Icom IC-705" && profilePort.value === 9205) profilePort.value = 50001
                            else if (currentText === "Elecraft K4" && profilePort.value === 50001) profilePort.value = 9205
                        }
                    }
                    ComboBox { id: profileTransport; model: ["Network", "Serial CAT + USB audio", "USB audio"]; Layout.fillWidth: true }
                }
                Label { text: "Host / port" }
                RowLayout {
                    TextField { id: profileHost; Layout.fillWidth: true; placeholderText: "Radio IP address" }
                    SpinBox { id: profilePort; from: 1; to: 65535; editable: true; value: 9205 }
                }
                TextField { id: profileUsername; placeholderText: "Network username (required for IC-705)"; Layout.fillWidth: true }
                Label { text: "Password (saved locally with this profile)" }
                TextField { id: profilePassword; echoMode: TextInput.Password; Layout.fillWidth: true }
                Label { text: "Future radio support: serial port, baud rate, audio devices" }
                RowLayout {
                    TextField { id: profileSerial; placeholderText: "/dev/… or COM port"; Layout.fillWidth: true }
                    SpinBox { id: profileBaud; from: 1200; to: 921600; stepSize: 1200; editable: true; value: 38400 }
                }
                TextField { id: profileAudioIn; placeholderText: "Audio input device"; Layout.fillWidth: true }
                TextField { id: profileAudioOut; placeholderText: "Audio output device"; Layout.fillWidth: true }
                Label { text: "Profiles retain layout and decode modes. K4 Network is operational; IC-705 Network supports receive audio and telemetry; transmit remains disabled. Restart after changing radio type."; wrapMode: Text.Wrap; Layout.fillWidth: true }
                RowLayout {
                    Button { text: "New"; enabled: appController.profileEditable; onClicked: profileDialog.edit({}) }
                    Button {
                        text: "Save / use"
                        enabled: appController.profileEditable
                        onClicked: {
                            const profile = Object.assign({}, profileDialog.editing, {
                                name: profileName.text, radioType: profileType.currentText,
                                connectionMethod: profileTransport.currentText, host: profileHost.text,
                                port: profilePort.value, password: profilePassword.text, username: profileUsername.text,
                                serialPort: profileSerial.text, baudRate: profileBaud.value,
                                audioInput: profileAudioIn.text, audioOutput: profileAudioOut.text })
                            if (appController.saveRadioProfile(profile).length) profileDialog.close()
                        }
                    }
                    Button { text: "Delete"; enabled: appController.profileEditable && !!profileDialog.editing.id && appController.stationStore.profiles.length > 1; onClicked: { if (appController.deleteRadioProfile(profileDialog.editing.id)) profileDialog.edit(appController.stationStore.activeProfile) } }
                }
            }
        }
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
                TextField { id: logFilter; placeholderText: "Filter callsign / country / mode"; Layout.fillWidth: true }
                Button { text: "New QSO"; onClicked: logEditor.openEntry({stationCall: appController.stationCallsign, stationGrid: appController.stationGrid, mode: "FT8"}) }
                Button { text: "Export ADIF…"; onClicked: adifExport.open() }
            }
            CheckBox { text: "Automatically log completed QSOs"; checked: appController.stationStore.autoLog; onToggled: appController.stationStore.autoLog = checked }
            Label { text: appController.stationStore.status; Layout.fillWidth: true; wrapMode: Text.Wrap }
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
                    property bool matches: (modelData.call + " " + (modelData.country || "") + " " + modelData.mode).toUpperCase().indexOf(logFilter.text.toUpperCase()) >= 0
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
                        Label { text: modelData.country || ""; Layout.fillWidth: true; elide: Text.ElideRight }
                        Button { text: "Edit"; onClicked: logEditor.openEntry(modelData) }
                    }
                }
            }
        }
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
            logMyCall.text = value.stationCall || appController.stationCallsign
            logMyGrid.text = value.stationGrid || appController.stationGrid
            logMode.currentIndex = value.mode === "FT4" ? 1 : 0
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
                RowLayout {
                    ComboBox { id: logMode; model: ["FT8", "FT4"] }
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
                        const value = Object.assign({}, logEditor.entry, { call: logCall.text, grid: logGrid.text.toUpperCase(),
                            mode: logMode.currentText, frequencyHz: Math.round(Number(logFrequency.text) * 1000000),
                            started: Date.parse(logStart.text), ended: Date.parse(logEnd.text),
                            reportSent: logSent.text, reportReceived: logReceived.text,
                            stationCall: logMyCall.text, stationGrid: logMyGrid.text.toUpperCase(),
                            powerWatts: Number(logPower.text), notes: logNotes.text })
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
            padding: 10
            background: Rectangle { color: "#171e27"; border.color: "#344150"; radius: 7 }
            RowLayout {
                anchors.fill: parent
                spacing: 8
                Label { text: "shDigital"; font.bold: true; font.pixelSize: 20; color: "#65c7e8" }
                ComboBox {
                    Layout.preferredWidth: 110
                    model: appController.stationStore.profiles
                    textRole: "name"
                    enabled: appController.profileEditable
                    currentIndex: {
                        const profiles = appController.stationStore.profiles
                        const id = appController.stationStore.activeProfile.id
                        return profiles.findIndex(function(profile) { return profile.id === id })
                    }
                    onActivated: function(index) {
                        const id = appController.stationStore.profiles[index].id
                        window.saveCurrentLayout()
                        appController.activateRadioProfile(id)
                    }
                }
                TextField {
                    id: hostField
                    Layout.preferredWidth: 120
                    placeholderText: "K4 IP address"
                    text: appController.savedHost
                    readOnly: appController.connected
                    color: "#eef4fa"
                    placeholderTextColor: "#8492a2"
                    background: Rectangle { color: "#202a36"; border.color: hostField.activeFocus ? "#65c7e8" : "#405063"; radius: 4 }
                }
                SpinBox {
                    id: portField
                    from: 1
                    to: 65535
                    value: appController.savedPort
                    editable: true
                    enabled: !appController.connected
                    Layout.preferredWidth: 82
                }
                TextField {
                    id: passwordField
                    Layout.preferredWidth: 120
                    text: appController.savedPassword
                    placeholderText: "Saved network password"
                    echoMode: TextInput.Password
                    readOnly: appController.connected
                    color: "#eef4fa"
                    placeholderTextColor: "#8492a2"
                    background: Rectangle { color: "#202a36"; border.color: passwordField.activeFocus ? "#65c7e8" : "#405063"; radius: 4 }
                    onAccepted: connectButton.clicked()
                }
                Button {
                    id: connectButton
                    text: appController.connected ? "Disconnect" : "Connect RX"
                    onClicked: {
                        if (appController.connected) appController.disconnectK4()
                        else appController.connectK4(hostField.text, portField.value,
                            passwordField.text, mainModeHolder.control.currentText,
                            subModeHolder.control.currentText)
                    }
                }
                Item { Layout.fillWidth: true }
                Rectangle {
                    Layout.preferredWidth: 9
                    Layout.preferredHeight: 9
                    radius: 5
                    color: appController.connected ? "#4bd38a" :
                           appController.connectionState === "Error" ? "#ef6b73" : "#d6a84b"
                }
                Label { text: appController.connectionState; font.bold: true }
                CheckBox {
                    visible: appController.supportsSubReceiver
                    text: "Sub RX"
                    checked: appController.subEnabled
                    onToggled: appController.subEnabled = checked
                }
                ToolButton {
                    text: "Station ▾"
                    onClicked: stationMenu.open()
                    Menu {
                        id: stationMenu
                        MenuItem { text: "Log QSO…"; onTriggered: logEditor.openEntry(appController.qsoLogDraft) }
                        MenuItem { text: "Logbook…"; onTriggered: logbookDialog.open() }
                        MenuItem { text: "Radio profiles…"; onTriggered: { window.saveCurrentLayout(); profileDialog.open() } }
                        MenuItem { text: "Countries / Club Log…"; onTriggered: countryDialog.open() }
                        MenuItem { text: "Decode highlights…"; onTriggered: highlightDialog.open() }
                        MenuItem { text: "Station settings…"; onTriggered: settingsDialog.open() }
                        MenuSeparator {}
                        MenuItem { text: "Clear decodes"; onTriggered: appController.clearDecodes() }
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
                radioMode: appController.mainRadioMode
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
                radioMode: appController.subRadioMode
                decodeModel: appController.subDecodes
                modeControl: subModeHolder
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 205
            }
        }

        Frame {
            Layout.fillWidth: true
            padding: 8
            background: Rectangle { color: "#171e27"; border.color: "#344150"; radius: 7 }
            RowLayout {
                anchors.fill: parent
                spacing: 10
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        objectName: "ic705TxFeedback"
                        text: appController.txFeedbackStatus
                        visible: text.length > 0
                        color: "#aeb9c6"
                        font.family: fixedFontFamily
                    }
                    Label {
                        text: appController.decodeSelected
                              ? appController.selectedReceiver + "  •  " + appController.selectedTarget
                                + (appController.selectedCountry.length ? "  ·  " + appController.selectedCountry : "")
                              : "Select a decoded message"
                        color: appController.decodeSelected ? "#65c7e8" : "#8f9cac"
                        font.bold: appController.decodeSelected
                    }
                    Label {
                        text: appController.decodeSelected
                              ? appController.selectedMessage + "   |   " + appController.selectedDialFrequency
                                + " + " + appController.selectedAudioFrequency
                              : "Selection establishes receiver identity and a guarded TX route intent."
                        color: "#aeb9c6"
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                        font.family: fixedFontFamily
                    }
                }
                Label {
                    visible: appController.decodeSelected
                             && appController.transmitSupported
                    text: "TX ROUTE " + appController.selectedTxRoute
                    color: "#66d19e"
                    font.bold: true
                }
                Label {
                    visible: appController.decodeSelected
                             && appController.transmitSupported
                    text: appController.qsoSequenceStatus
                    color: "#d6a84b"
                    font.pixelSize: 11
                }
                ComboBox {
                    id: qsoMessageCombo
                    visible: appController.decodeSelected
                             && appController.transmitSupported
                    enabled: appController.qsoMessages.length > 0
                             && !appController.txPreviewRunning
                    Layout.preferredWidth: 210
                    model: appController.qsoMessages
                    currentIndex: appController.qsoMessageIndex
                    font.family: fixedFontFamily
                    onActivated: function(index) {
                        appController.setQsoMessageIndex(index)
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: enabled
                                  ? "TX message; selecting a message stops auto QSO until Transmit is pressed"
                                  : "Set your callsign and grid in Settings"
                }
                Button {
                    visible: (appController.decodeSelected || appController.ic705LevelTestAvailable)
                             && appController.transmitSupported
                    Layout.preferredWidth: 150
                    highlighted: appController.txCalibrationCurrent
                                 && appController.onAirConfirmed
                    text: appController.txWorkflowAction
                    enabled: appController.transmitSupported
                             && !appController.routeTestRunning
                    onClicked: appController.startTxWorkflow()
                    ToolTip.visible: hovered
                    ToolTip.text: appController.txWorkflowStatus
                }
                Button {
                    visible: appController.ic705LevelTestAvailable && appController.transmitSupported
                    text: "Test TX level"
                    enabled: !appController.txPreviewRunning && !appController.automaticQso
                    onClicked: ic705CalibrationDialog.open()
                }
                Button {
                    text: "HALT TX"
                    enabled: appController.automaticQso
                             || appController.txSafetyArmed
                             || appController.txPreviewRunning
                             || appController.txWorkflowAction === "Cancel calibration"
                    palette.button: "#7a252b"
                    onClicked: appController.haltTx()
                    ToolTip.visible: hovered
                    ToolTip.text: "Immediately revokes transmit authorization"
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
            spacing: 10
            Label { text: "RX packets " + appController.audioPackets; color: "#8f9cac"; font.pixelSize: 11 }
            Label { text: "Dropped " + appController.droppedPackets; color: appController.droppedPackets ? "#ff858c" : "#8f9cac"; font.pixelSize: 11 }
            Label {
                text: "Decode " + appController.decodeBatches + " · " + appController.decodeTiming
                color: "#8f9cac"
                font.pixelSize: 11
                ToolTip.visible: decodeTimingHover.hovered
                ToolTip.text: appController.decodeTimingDetail
                HoverHandler { id: decodeTimingHover }
            }
            Label {
                visible: appController.transmitSupported
                text: appController.txAlcStatus
                color: "#d6a84b"
                font.pixelSize: 11
                font.bold: true
                Layout.maximumWidth: 190
                elide: Text.ElideRight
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
                ToolTip.text: "Saved TX audio level percent; monitor the selected radio’s ALC and SWR"
            }
            Label {
                visible: appController.transmitSupported
                text: appController.txSafetyStatus
                color: "#66d19e"
                font.pixelSize: 11
                font.bold: true
                Layout.maximumWidth: 180
                elide: Text.ElideRight
                ToolTip.visible: safetyHover.hovered
                ToolTip.text: text
                HoverHandler { id: safetyHover }
            }
            Label {
                visible: appController.transmitSupported
                         && appController.decodeSelected
                         && !appController.txPreviewRunning
                text: appController.txWorkflowStatus
                color: appController.onAirConfirmed ? "#66d19e" : "#d6a84b"
                font.pixelSize: 11
                font.bold: true
                Layout.maximumWidth: 230
                elide: Text.ElideRight
            }
            Item { Layout.fillWidth: true }
            Label {
                objectName: "radioWorkflowStatus"
                text: appController.ic705LevelTestAvailable || !appController.transmitSupported
                      ? appController.txWorkflowStatus
                      : appController.routeTestRunning
                        ? appController.routeTestStatus : appController.txPreviewStatus
                color: appController.txPreviewRunning || appController.routeTestRunning
                       ? "#d6a84b" : "#65c7e8"
                font.bold: true
                font.pixelSize: 11
                Layout.maximumWidth: appController.ic705LevelTestAvailable || !appController.transmitSupported ? 560 : 280
                elide: Text.ElideRight
                ToolTip.visible: previewHover.hovered
                ToolTip.text: text
                HoverHandler { id: previewHover }
            }
        }
    }
}
