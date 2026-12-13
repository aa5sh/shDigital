// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation

/// Talks to the CP2105 driver extension through its user client.
@MainActor
final class CP2105Connection: ObservableObject {
    @Published private(set) var connected = false
    @Published private(set) var status = "Not connected"
    @Published private(set) var lines: [String] = []

    private var connection: io_connect_t = 0
    private var pollTimer: Timer?
    private var pending = ""

    func connect(interface: Int, baud: UInt64, stopBits: UInt64) {
        disconnect()
        let name = interface == 0 ? kCP2105ServiceName0 : kCP2105ServiceName1
        let service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceNameMatching(name))
        guard service != IO_OBJECT_NULL else {
            status = "Driver service \(name) not found. Is the FTX-1 plugged in and the driver turned on in Settings?"
            return
        }
        defer { IOObjectRelease(service) }

        var conn: io_connect_t = 0
        var ret = IOServiceOpen(service, mach_task_self_, 0, &conn)
        guard ret == KERN_SUCCESS else { status = "IOServiceOpen failed: \(hex(ret))"; return }
        connection = conn

        var input: [UInt64] = [baud, stopBits]
        ret = IOConnectCallScalarMethod(connection, kCP2105SelectorConfigure.rawValue, &input, 2, nil, nil)
        guard ret == KERN_SUCCESS else { status = "Configure failed: \(hex(ret))"; disconnect(); return }

        connected = true
        status = "Connected to interface \(interface) at \(baud) baud"
        pollTimer = Timer.scheduledTimer(withTimeInterval: 0.05, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.poll() }
        }
    }

    func disconnect() {
        pollTimer?.invalidate()
        pollTimer = nil
        if connection != 0 { IOServiceClose(connection); connection = 0 }
        if connected { status = "Disconnected" }
        connected = false
        pending = ""
    }

    func send(_ command: String) {
        guard connected, let bytes = command.data(using: .ascii), !bytes.isEmpty else { return }
        var written: UInt64 = 0
        var outCount: UInt32 = 1
        let ret = bytes.withUnsafeBytes { raw in
            IOConnectCallMethod(connection, kCP2105SelectorWrite.rawValue, nil, 0,
                                raw.baseAddress, raw.count, &written, &outCount, nil, nil)
        }
        append(ret == KERN_SUCCESS ? "→ \(command)" : "write failed \(hex(ret)) (\(written) bytes)")
    }

    func refreshStatus() {
        guard connected else { return }
        var out = [UInt64](repeating: 0, count: 4)
        var count: UInt32 = 4
        let ret = IOConnectCallScalarMethod(connection, kCP2105SelectorStatus.rawValue, nil, 0, &out, &count)
        if ret == KERN_SUCCESS {
            append("status: interface \(out[0]), reading \(out[1] != 0), last error \(hex(Int32(truncatingIfNeeded: out[2]))), dropped \(out[3])")
        } else {
            append("status failed \(hex(ret))")
        }
    }

    private func poll() {
        guard connected else { return }
        var buffer = [UInt8](repeating: 0, count: Int(kCP2105MaxTransfer))
        var size = buffer.count
        let ret = IOConnectCallStructMethod(connection, kCP2105SelectorRead.rawValue, nil, 0, &buffer, &size)
        guard ret == KERN_SUCCESS else {
            append("read failed \(hex(ret)); disconnecting")
            disconnect()
            return
        }
        guard size > 0 else { return }
        pending += String(decoding: buffer[0..<size], as: UTF8.self)
        // Yaesu CAT replies end with ';'.
        while let end = pending.firstIndex(of: ";") {
            append("← " + pending[...end])
            pending.removeSubrange(...end)
        }
    }

    private func append(_ line: String) {
        lines.append(line)
        if lines.count > 500 { lines.removeFirst(lines.count - 500) }
    }

    private func hex(_ value: Int32) -> String { String(format: "0x%08x", UInt32(bitPattern: value)) }
}
