// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

@main
struct USBCATSpikeApp: App {
    var body: some Scene {
        WindowGroup { ContentView() }
    }
}

struct SerialPort: Identifiable, Hashable {
    let id: String          // driver service name
    let label: String
    let framing: Framing
    let defaultBaud: UInt64

    static let all: [SerialPort] = [
        SerialPort(id: kFTX1ServiceEnhanced, label: "FTX-1 Enhanced (CAT-1)", framing: .yaesu, defaultBaud: 38400),
        SerialPort(id: kFTX1ServiceStandard, label: "FTX-1 Standard", framing: .yaesu, defaultBaud: 38400),
        SerialPort(id: kIC705ServicePort1, label: "IC-705 USB port 1 (CI-V)", framing: .icomCIV, defaultBaud: 115200),
        SerialPort(id: kIC705ServicePort2, label: "IC-705 USB port 2", framing: .icomCIV, defaultBaud: 115200),
    ]
}

struct QuickCommand: Hashable {
    let label: String
    let bytes: [UInt8]
}

/// CAT test. The quick buttons are queries only; the text field sends whatever is typed.
struct ContentView: View {
    @StateObject private var port = SerialConnection()
    @State private var selected = SerialPort.all[0]
    @State private var baud: UInt64 = 38400
    @State private var stopBits: UInt64 = 1
    @State private var command = "FA;"

    private var quickCommands: [QuickCommand] {
        switch selected.framing {
        case .yaesu:
            return ["FA;", "FB;", "IF;", "ID;", "MD0;", "SM0;"].map { QuickCommand(label: $0, bytes: Array($0.utf8)) }
        case .icomCIV:
            return [
                QuickCommand(label: "Read freq (03)", bytes: CIV.frame([0x03])),
                QuickCommand(label: "Read mode (04)", bytes: CIV.frame([0x04])),
                QuickCommand(label: "Radio ID (19 00)", bytes: CIV.frame([0x19, 0x00])),
                QuickCommand(label: "S-meter (15 02)", bytes: CIV.frame([0x15, 0x02])),
            ]
        }
    }

    var body: some View {
        NavigationStack {
            Form {
                Section("Port") {
                    Picker("Port", selection: $selected) {
                        ForEach(SerialPort.all) { Text($0.label).tag($0) }
                    }
                    .onChange(of: selected) { _, newPort in
                        port.disconnect()
                        baud = newPort.defaultBaud
                        command = newPort.framing == .yaesu ? "FA;" : "FE FE A4 E0 03 FD"
                    }
                    Picker("Baud", selection: $baud) {
                        ForEach([4800, 9600, 19200, 38400, 115200] as [UInt64], id: \.self) { Text("\($0)").tag($0) }
                    }
                    Picker("Stop bits", selection: $stopBits) {
                        Text("1").tag(UInt64(1))
                        Text("2").tag(UInt64(2))
                    }
                    HStack {
                        Button(port.connected ? "Reconnect" : "Connect") {
                            port.connect(service: selected.id, baud: baud, stopBits: stopBits, framing: selected.framing)
                        }
                        Spacer()
                        Button("Driver status") { port.refreshStatus() }.disabled(!port.connected)
                        Spacer()
                        Button("Disconnect", role: .destructive) { port.disconnect() }.disabled(!port.connected)
                    }
                    .buttonStyle(.borderless) // otherwise a Form row fires every button in it
                    Text(port.status).font(.footnote).foregroundStyle(.secondary)
                }
                Section("Commands (quick buttons are queries only)") {
                    HStack {
                        ForEach(quickCommands, id: \.self) { cmd in
                            Button(cmd.label) { port.send(cmd.bytes, label: label(for: cmd.bytes)) }.buttonStyle(.bordered)
                        }
                    }
                    .disabled(!port.connected)
                    HStack {
                        TextField(selected.framing == .yaesu ? "Command" : "Hex bytes", text: $command)
                            .textInputAutocapitalization(.characters)
                            .autocorrectionDisabled()
                            .font(.body.monospaced())
                        Button("Send") { sendTyped() }.disabled(!port.connected)
                    }
                }
                Section("Log") {
                    ForEach(Array(port.lines.enumerated().reversed()), id: \.offset) { _, line in
                        Text(line).font(.body.monospaced())
                    }
                }
            }
            .navigationTitle("USB CAT spike")
        }
    }

    private func label(for bytes: [UInt8]) -> String {
        selected.framing == .yaesu ? String(decoding: bytes, as: UTF8.self) : SerialConnection.hexString(bytes)
    }

    private func sendTyped() {
        switch selected.framing {
        case .yaesu:
            port.send(Array(command.utf8), label: command)
        case .icomCIV:
            if let bytes = CIV.parseHex(command) { port.send(bytes, label: SerialConnection.hexString(bytes)) }
        }
    }
}
