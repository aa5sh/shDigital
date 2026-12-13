// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

@main
struct CP2105SpikeApp: App {
    var body: some Scene {
        WindowGroup { ContentView() }
    }
}

/// CAT test. The quick buttons are queries only; the text field sends whatever is typed.
struct ContentView: View {
    @StateObject private var port = CP2105Connection()
    @State private var interface = 0
    @State private var baud: UInt64 = 38400
    @State private var stopBits: UInt64 = 1
    @State private var command = "FA;"

    private let quickCommands = ["FA;", "FB;", "IF;", "ID;", "MD0;", "SM0;"]

    var body: some View {
        NavigationStack {
            Form {
                Section("Port") {
                    Picker("CP2105 interface", selection: $interface) {
                        Text("0 – Enhanced (CAT-1)").tag(0)
                        Text("1 – Standard").tag(1)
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
                            port.connect(interface: interface, baud: baud, stopBits: stopBits)
                        }
                        Spacer()
                        Button("Driver status") { port.refreshStatus() }.disabled(!port.connected)
                        Spacer()
                        Button("Disconnect", role: .destructive) { port.disconnect() }.disabled(!port.connected)
                    }
                    .buttonStyle(.borderless) // otherwise a Form row fires every button in it
                    Text(port.status).font(.footnote).foregroundStyle(.secondary)
                }
                Section("CAT (quick buttons are queries only)") {
                    HStack {
                        ForEach(quickCommands, id: \.self) { cmd in
                            Button(cmd) { port.send(cmd) }.buttonStyle(.bordered)
                        }
                    }
                    .disabled(!port.connected)
                    HStack {
                        TextField("Command", text: $command)
                            .textInputAutocapitalization(.characters)
                            .autocorrectionDisabled()
                            .font(.body.monospaced())
                        Button("Send") { port.send(command) }.disabled(!port.connected)
                    }
                }
                Section("Log") {
                    ForEach(Array(port.lines.enumerated().reversed()), id: \.offset) { _, line in
                        Text(line).font(.body.monospaced())
                    }
                }
            }
            .navigationTitle("FTX-1 USB CAT spike")
        }
    }
}
