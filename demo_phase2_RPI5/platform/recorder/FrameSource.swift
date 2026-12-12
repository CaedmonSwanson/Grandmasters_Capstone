// Read a preview's queued native frames in the order display.c presents them.
// Each frame carries its capture time on the Mac's host clock.

import CoreVideo
import Darwin
import Foundation

struct RecorderError: LocalizedError {
    let message: String
    init(_ message: String) { self.message = message }
    var errorDescription: String? { message }
}

enum DemoDisplay: Int, CaseIterable {
    case main, second

    var width: Int { self == .main ? 1600 : 1024 }
    var height: Int { self == .main ? 1200 : 768 }
    var file: String { self == .main ? "primary.frame" : "secondary.frame" }
    var title: String { self == .main ? "Main" : "Second" }
}

final class FrameSource {
    struct Frame {
        let sequence: UInt64
        let timestamp: UInt64
    }

    // Display.c writes a 16-byte queue header (sequence, request, ready).
    // Each of the 12 slots has a host timestamp followed by bottom-up BGRA.
    static let slots = 12
    static let headerSize = 16
    static let timestampSize = 8
    private let fd: Int32
    private let mapped: UnsafeMutableRawPointer
    private let size: Int
    private let slotSize: Int
    private let localLock = NSLock()
    private var request: UInt32 = 0
    private var firstSequence: UInt64 = 1
    let display: DemoDisplay

    init(_ display: DemoDisplay, in directory: URL) throws {
        self.display = display
        let pixels = display.width * display.height * 4
        slotSize = Self.timestampSize + pixels
        size = Self.headerSize + Self.slots * slotSize
        let path = directory.appendingPathComponent(display.file).path
        fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0o600)
        guard fd >= 0 else { throw RecorderError("Could not create the \(display.title) frame buffer.") }
        guard ftruncate(fd, off_t(size)) == 0,
              let mapping = mmap(nil, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0),
              mapping != MAP_FAILED else {
            close(fd)
            throw RecorderError("Could not map the \(display.title) frame buffer.")
        }
        mapped = mapping
    }

    deinit {
        munmap(mapped, size)
        close(fd)
    }

    var ready: Bool {
        guard localLock.try() else { return false }
        defer { localLock.unlock() }
        guard flock(fd, LOCK_SH | LOCK_NB) == 0 else { return false }
        defer { flock(fd, LOCK_UN) }
        return mapped.load(fromByteOffset: 12, as: UInt32.self) != 0
    }

    func requestFrames(_ enabled: Bool) {
        localLock.lock()
        defer { localLock.unlock() }
        guard flock(fd, LOCK_EX) == 0 else { return }
        if enabled {
            request += 1
            firstSequence = mapped.load(as: UInt64.self) + 1
        }
        mapped.storeBytes(of: enabled ? request : 0, toByteOffset: 8, as: UInt32.self)
        flock(fd, LOCK_UN)
    }

    func copyFrame(into buffer: CVPixelBuffer, after sequence: UInt64, from start: UInt64 = 0,
                   before end: UInt64 = .max, newest: Bool = false) -> Frame? {
        guard localLock.try() else { return nil }
        defer { localLock.unlock() }
        guard flock(fd, LOCK_SH | LOCK_NB) == 0 else { return nil }
        let latest = mapped.load(as: UInt64.self)
        let oldestRetained = latest > UInt64(Self.slots) ? latest - UInt64(Self.slots) + 1 : 1
        var next = max(sequence + 1, firstSequence, oldestRetained)
        var slot: UnsafeMutableRawPointer? = nil
        var result: Frame?
        // Discard frames queued before narration began without copying their pixels.
        while next <= latest {
            let index = Int((next - 1) % UInt64(Self.slots))
            let frame = mapped + Self.headerSize + index * slotSize
            let timestamp = frame.load(as: UInt64.self)
            if timestamp >= end { break }
            if timestamp >= start {
                slot = frame
                result = Frame(sequence: next, timestamp: timestamp)
                if !newest { break }
            }
            next += 1
        }
        guard let slot else {
            flock(fd, LOCK_UN)
            return nil
        }
        let width = display.width, height = display.height, rowBytes = width * 4
        guard CVPixelBufferGetWidth(buffer) == width, CVPixelBufferGetHeight(buffer) == height,
              CVPixelBufferLockBaseAddress(buffer, []) == kCVReturnSuccess else {
            flock(fd, LOCK_UN)
            return nil
        }
        defer { CVPixelBufferUnlockBaseAddress(buffer, []) }
        guard let base = CVPixelBufferGetBaseAddress(buffer) else {
            flock(fd, LOCK_UN)
            return nil
        }
        let pixels = slot + Self.timestampSize
        let stride = CVPixelBufferGetBytesPerRow(buffer)
        for row in 0..<height {
            memcpy(base + row * stride, pixels + (height - 1 - row) * rowBytes, rowBytes)
        }
        flock(fd, LOCK_UN)
        return result
    }
}
