// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation

/// How replies are split into lines for the log.
enum Framing {
    case yaesu   // ASCII, each reply ends with ';'
    case icomCIV // binary frames FE FE … FD
}

/// Talks to one USBSerialDriver port through its user client.
@MainActor
final class SerialConnection: ObservableObject {
    @Published private(set) var connected = false
    @Published private(set) var status = "Not connected"
    @Published private(set) var lines: [String] = []

    private var connection: io_connect_t = 0
    private var pollTimer: Timer?
    private var pending = [UInt8]()
    private var framing = Framing.yaesu

    func connect(service name: String, baud: UInt64, stopBits: UInt64, framing: Framing) {
        disconnect()
        self.framing = framing
        let service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceNameMatching(name))
        guard service != IO_OBJECT_NULL else {
            status = "Driver service \(name) not found. Is the radio plugged in and the driver turned on in Settings?"
            return
        }
        defer { IOObjectRelease(service) }

        var conn: io_connect_t = 0
        var ret = IOServiceOpen(service, mach_task_self_, 0, &conn)
        guard ret == KERN_SUCCESS else { status = "IOServiceOpen failed: \(hex(ret))"; return }
        connection = conn

        var input: [UInt64] = [baud, stopBits]
        ret = IOConnectCallScalarMethod(connection, kUSBSerialSelectorConfigure.rawValue, &input, 2, nil, nil)
        guard ret == KERN_SUCCESS else { status = "Configure failed: \(hex(ret))"; disconnect(); return }

        connected = true
        status = "Connected to \(name) at \(baud) baud"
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
        pending.removeAll()
    }

    func send(_ bytes: [UInt8], label: String) {
        guard connected, !bytes.isEmpty else { return }
        var written: UInt64 = 0
        var outCount: UInt32 = 1
        let ret = bytes.withUnsafeBytes { raw in
            IOConnectCallMethod(connection, kUSBSerialSelectorWrite.rawValue, nil, 0,
                                raw.baseAddress, raw.count, &written, &outCount, nil, nil)
        }
        append(ret == KERN_SUCCESS ? "→ \(label)" : "write failed \(hex(ret)) (\(written) bytes)")
    }

    func refreshStatus() {
        guard connected else { return }
        var out = [UInt64](repeating: 0, count: 4)
        var count: UInt32 = 4
        let ret = IOConnectCallScalarMethod(connection, kUSBSerialSelectorStatus.rawValue, nil, 0, &out, &count)
        if ret == KERN_SUCCESS {
            append("status: interface \(out[0]), reading \(out[1] != 0), last error \(hex(Int32(truncatingIfNeeded: out[2]))), dropped \(out[3])")
        } else {
            append("status failed \(hex(ret))")
        }
    }

    private func poll() {
        guard connected else { return }
        var buffer = [UInt8](repeating: 0, count: Int(kUSBSerialMaxTransfer))
        var size = buffer.count
        let ret = IOConnectCallStructMethod(connection, kUSBSerialSelectorRead.rawValue, nil, 0, &buffer, &size)
        guard ret == KERN_SUCCESS else {
            append("read failed \(hex(ret)); disconnecting")
            disconnect()
            return
        }
        guard size > 0 else { return }
        pending += buffer[0..<size]
        let terminator: UInt8 = framing == .yaesu ? 0x3B : 0xFD // ';' or CI-V end of message
        while let end = pending.firstIndex(of: terminator) {
            let frame = Array(pending[...end])
            pending.removeSubrange(...end)
            append("← " + describe(frame))
        }
        if pending.count > 1024 { append("← (unterminated) " + Self.hexString(pending)); pending.removeAll() }
    }

    private func describe(_ frame: [UInt8]) -> String {
        switch framing {
        case .yaesu:
            return String(decoding: frame, as: UTF8.self)
        case .icomCIV:
            var text = Self.hexString(frame)
            if let decoded = CIV.describe(frame) { text += "   " + decoded }
            return text
        }
    }

    private func append(_ line: String) {
        lines.append(line)
        if lines.count > 500 { lines.removeFirst(lines.count - 500) }
    }

    static func hexString(_ bytes: [UInt8]) -> String {
        bytes.map { String(format: "%02X", $0) }.joined(separator: " ")
    }

    private func hex(_ value: Int32) -> String { String(format: "0x%08x", UInt32(bitPattern: value)) }
}

/// Icom CI-V helpers for the IC-705 (default address 0xA4, controller 0xE0).
enum CIV {
    static let radio: UInt8 = 0xA4
    static let controller: UInt8 = 0xE0

    static func frame(_ body: [UInt8]) -> [UInt8] { [0xFE, 0xFE, radio, controller] + body + [0xFD] }

    /// Parses space-separated hex such as "FE FE A4 E0 03 FD".
    static func parseHex(_ text: String) -> [UInt8]? {
        let parts = text.split(whereSeparator: { $0 == " " || $0 == "," })
        let bytes = parts.compactMap { UInt8($0, radix: 16) }
        return bytes.count == parts.count && !bytes.isEmpty ? bytes : nil
    }

    static func describe(_ f: [UInt8]) -> String? {
        guard f.count >= 6, f[0] == 0xFE, f[1] == 0xFE else { return nil }
        if f[3] == controller && f[2] == radio { return "(echo of our command)" }
        let cmd = f[4]
        let data = Array(f[5..<(f.count - 1)])
        switch cmd {
        case 0xFB: return "OK"
        case 0xFA: return "NG (rejected)"
        case 0x03 where data.count == 5, 0x00 where data.count == 5:
            return "frequency \(formatHz(bcdLittleEndian(data))) Hz"
        case 0x19 where data.count == 2 && data[0] == 0x00:
            return String(format: "transceiver ID 0x%02X", data[1])
        default: return nil
        }
    }

    // CI-V frequencies are BCD, least significant byte first, two digits per byte.
    static func bcdLittleEndian(_ bytes: [UInt8]) -> UInt64 {
        var value: UInt64 = 0
        for byte in bytes.reversed() { value = value * 100 + UInt64(byte >> 4) * 10 + UInt64(byte & 0x0F) }
        return value
    }

    static func formatHz(_ hz: UInt64) -> String {
        let f = NumberFormatter()
        f.numberStyle = .decimal
        return f.string(from: NSNumber(value: hz)) ?? "\(hz)"
    }
}
