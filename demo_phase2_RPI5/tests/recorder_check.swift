// Check that bursts of frames retain their capture cadence in a widescreen MP4.
// Pass --previews to record from the hidden talk windows with a scripted cursor.

import AVFoundation
import CoreGraphics
import Foundation

@main
struct RecorderCheck {
    static func main() async {
        do { try await run() }
        catch {
            FileHandle.standardError.write(Data(("Recorder check: " + error.localizedDescription + "\n").utf8))
            exit(1)
        }
    }

    static func run() async throws {
        let project = URL(fileURLWithPath: FileManager.default.currentDirectoryPath)
        let directory = URL(fileURLWithPath: "/tmp").appendingPathComponent("ece453-recorder-check-" + UUID().uuidString)
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: false,
                                                attributes: [.posixPermissions: 0o700])
        let feeds = try DemoDisplay.allCases.map { try FrameSource($0, in: directory) }
        let previews = CommandLine.arguments.contains("--previews") ? try startPreviews(project: project, in: directory) : nil
        defer {
            if let (child, pipe) = previews {
                try? pipe.fileHandleForWriting.close()
                child.waitUntilExit()
            }
        }
        if let (child, _) = previews {
            for _ in 0..<100 {
                if feeds.allSatisfy({ $0.ready }) || !child.isRunning { break }
                try await Task.sleep(for: .milliseconds(150))
            }
            guard feeds.allSatisfy({ $0.ready }) else {
                throw RecorderError("Hidden previews failed. Logs: \(directory.path)")
            }
            try await Task.sleep(for: .seconds(2))
        }
        if CommandLine.arguments.contains("--frames-only") {
            for display in DemoDisplay.allCases {
                try checkFrame(display, feed: feeds[display.rawValue], in: directory)
            }
            print("Recorder frame check passed. Both native feeds have upright scanlines.")
            try FileManager.default.removeItem(at: directory)
            return
        }
        let video = try VideoTake(in: directory, feeds: feeds, source: .main) { error in
            print("Encoder: \(error.localizedDescription)")
        }
        let start = hostTime() + CMTime(value: 1, timescale: 10)
        video.start(at: start)
        if previews == nil {
            try await burstFrames(.main, in: directory, start: start, indices: 0..<60)
            video.select(.second, at: start + CMTime(seconds: 1, preferredTimescale: 60))
            try await burstFrames(.second, in: directory, start: start, indices: 60..<120)
            video.select(.both, at: start + CMTime(seconds: 2, preferredTimescale: 60))
            try await burstFrames(.both, in: directory, start: start, indices: 120..<180)
        } else {
            try await Task.sleep(for: .seconds(6.1))
            video.select(.second)
            try await Task.sleep(for: .seconds(1))
            video.select(.both)
            try await Task.sleep(for: .seconds(1))
        }
        let recorded = try await video.finish(at: hostTime())
        let audio = directory.appendingPathComponent("fixture.m4a")
        try makeAudio(at: audio, seconds: previews == nil ? 4 : 10)
        let mp4 = directory.appendingPathComponent("demo.mp4")
        try await exportTake(video: recorded, audio: audio, importFile: true, to: mp4)

        let asset = AVURLAsset(url: mp4)
        guard let picture = try await asset.loadTracks(withMediaType: .video).first,
              let voice = try await asset.loadTracks(withMediaType: .audio).first else {
            throw RecorderError("The finished MP4 is missing video or narration.")
        }
        let frameSize = try await picture.load(.naturalSize)
        let audioRange = try await voice.load(.timeRange)
        let duration = try await asset.load(.duration)
        let fps = try await picture.load(.nominalFrameRate)
        let expected = previews == nil ? 3.0 : 8.0
        guard frameSize.width == 1920, frameSize.height == 1080,
              abs(duration.seconds - expected) < 0.3, abs(audioRange.duration.seconds - duration.seconds) < 0.08 else {
            throw RecorderError("Unexpected encode: \(frameSize), video \(duration.seconds)s, audio \(audioRange.duration.seconds)s.")
        }
        let generator = AVAssetImageGenerator(asset: asset)
        generator.requestedTimeToleranceAfter = .zero
        generator.requestedTimeToleranceBefore = .zero
        let a = try await generator.image(at: CMTime(seconds: 0.5, preferredTimescale: 60)).image
        let b = try await generator.image(at: CMTime(seconds: expected - 1.5, preferredTimescale: 60)).image
        let both = try await generator.image(at: CMTime(seconds: expected - 0.5, preferredTimescale: 60)).image
        guard a.dataProvider?.data != b.dataProvider?.data else {
            throw RecorderError("Both selections produced the same frame.")
        }
        if previews != nil { try checkCursor(in: a) }
        else { try checkFraming(a, b, both) }
        try checkCadence(asset, track: picture, exact: previews == nil)
        print("Recorder check passed. 1920 × 1080, \(duration.seconds)s H.264/AAC at \(fps) fps, Main → Second → Both.")
        if ProcessInfo.processInfo.environment["LAB_KEEP_RECORDER_CHECK"] == "1" {
            print(mp4.path)
        } else {
            try FileManager.default.removeItem(at: directory)
        }
    }

    static func startPreviews(project: URL, in directory: URL) throws -> (Process, Pipe) {
        let child = Process()
        child.currentDirectoryURL = project
        child.executableURL = URL(fileURLWithPath: "/usr/bin/python3")
        child.arguments = [project.appendingPathComponent("platform/talk_recorder.py").path, "--previews", directory.path]
        child.environment = ProcessInfo.processInfo.environment.merging([
            "LAB_HIDDEN_WINDOW": "1",
            "LAB_TALK_SCRIPT": "slide sys_overview; move 177 177; wait 4; drag 177 177 1320 235 4; wait 8",
        ]) { _, new in new }
        let pipe = Pipe()
        child.standardInput = pipe
        try child.run()
        return (child, pipe)
    }

    static func checkCursor(in image: CGImage) throws {
        // At this point the script has parked the arrow over the black area.
        let box = CGRect(x: 398, y: 159, width: 19, height: 26)
        guard let region = image.cropping(to: box),
              let context = CGContext(data: nil, width: region.width, height: region.height,
                                      bitsPerComponent: 8, bytesPerRow: region.width * 4,
                                      space: CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue),
              let data = context.data?.assumingMemoryBound(to: UInt8.self) else {
            throw RecorderError("Could not inspect the recorded cursor.")
        }
        context.draw(region, in: CGRect(x: 0, y: 0, width: region.width, height: region.height))
        let count = (0..<(region.width * region.height)).filter { data[$0 * 4] > 220 && data[$0 * 4 + 1] > 220 }.count
        guard count >= 10 else { throw RecorderError("The scripted cursor is missing from the main display recording.") }
    }

    static func checkFraming(_ main: CGImage, _ second: CGImage, _ both: CGImage) throws {
        func pixel(_ image: CGImage, at x: Int, _ y: Int) throws -> UInt8 {
            guard let sample = image.cropping(to: CGRect(x: x, y: y, width: 1, height: 1)),
                  let context = CGContext(data: nil, width: 1, height: 1, bitsPerComponent: 8, bytesPerRow: 4,
                                          space: CGColorSpaceCreateDeviceRGB(),
                                          bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue),
                  let bytes = context.data?.assumingMemoryBound(to: UInt8.self) else {
                throw RecorderError("Could not inspect an output frame.")
            }
            context.draw(sample, in: CGRect(x: 0, y: 0, width: 1, height: 1))
            return bytes[0]
        }
        guard try pixel(main, at: 120, 600) < 10, try pixel(main, at: 960, 600) > 35,
              try pixel(second, at: 1800, 600) < 10, try pixel(second, at: 960, 600) > 125,
              try pixel(both, at: 470, 590) > 125, try pixel(both, at: 800, 590) < 10,
              try pixel(both, at: 1320, 590) > 35, try pixel(both, at: 1320, 590) < 125,
              try pixel(both, at: 470, 180) < 10, try pixel(both, at: 1320, 180) > 35 else {
            throw RecorderError("The widescreen framing or display order is incorrect.")
        }
    }

    static func burstFrames(_ layout: RecordingLayout, in directory: URL, start: CMTime,
                            indices: Range<Int>) async throws {
        let pictures = layout.displays.map { ($0, fixturePixels($0)) }
        for base in stride(from: indices.lowerBound, to: indices.upperBound, by: 3) {
            let arrival = start + CMTime(value: Int64(base + 3), timescale: 60)
            try await Task.sleep(for: .seconds(max(0, (arrival - hostTime()).seconds)))
            let times = (base ..< base + 3).map { start + CMTime(value: Int64($0), timescale: 60) }
            for (display, pixels) in pictures {
                try publish(display, in: directory, timestamps: times.map(CMClockConvertHostTimeToSystemUnits), pixels: pixels)
            }
        }
    }

    static func checkCadence(_ asset: AVURLAsset, track: AVAssetTrack, exact: Bool) throws {
        let reader = try AVAssetReader(asset: asset)
        let output = AVAssetReaderTrackOutput(track: track, outputSettings: nil)
        reader.add(output)
        guard reader.startReading() else { throw reader.error ?? RecorderError("Could not read the encoded frames.") }
        var times = [Double]()
        while let sample = output.copyNextSampleBuffer() {
            if sample.numSamples > 0 && sample.duration > .zero {
                times.append(sample.presentationTimeStamp.seconds)
            }
        }
        let gaps = zip(times, times.dropFirst()).map { $1 - $0 }
        guard let largestGap = gaps.max() else { throw RecorderError("The finished MP4 has too few frames.") }
        if exact {
            guard times.count == 180, gaps.allSatisfy({ abs($0 - 1.0 / 60.0) < 0.001 }) else {
                throw RecorderError("Bursts changed capture timing. Frames: \(times.count), largest gap: \(largestGap)s.")
            }
        }
        print("Capture cadence: \(times.count) frames, largest frame interval \(Int(largestGap * 1000)) ms.")
    }

    // A different color and native resolution for each source. The real
    // producer in display.c uses the same header and file lock.
    static func fixturePixels(_ display: DemoDisplay) -> Data {
        let base = display == .main ? 70 : 180
        let half = display.width * display.height * 2
        return Data(repeating: UInt8(base), count: half) + Data(repeating: UInt8(base + 40), count: half)
    }

    static func publish(_ display: DemoDisplay, in directory: URL, timestamps: [UInt64], pixels: Data) throws {
        let file = try FileHandle(forUpdating: directory.appendingPathComponent(display.file))
        defer { try? file.close() }
        guard flock(file.fileDescriptor, LOCK_EX) == 0 else {
            throw RecorderError("Could not lock the fixture frame.")
        }
        defer { flock(file.fileDescriptor, LOCK_UN) }
        let header = try file.read(upToCount: FrameSource.headerSize)!
        var sequence = header.withUnsafeBytes { $0.loadUnaligned(as: UInt64.self) }
        let stride = FrameSource.timestampSize + pixels.count
        for time in timestamps {
            let offset = FrameSource.headerSize + Int(sequence % UInt64(FrameSource.slots)) * stride
            try file.seek(toOffset: UInt64(offset))
            try file.write(contentsOf: withUnsafeBytes(of: time) { Data($0) })
            try file.write(contentsOf: pixels)
            sequence += 1
        }
        try file.seek(toOffset: 0)
        try file.write(contentsOf: withUnsafeBytes(of: sequence) { Data($0) })
    }

    static func checkFrame(_ display: DemoDisplay, feed: FrameSource, in directory: URL) throws {
        feed.requestFrames(true)
        try publish(display, in: directory, timestamps: [101, 201, 301], pixels: fixturePixels(display))
        var output: CVPixelBuffer?
        let width = display.width, height = display.height
        let result = CVPixelBufferCreate(nil, width, height, kCVPixelFormatType_32BGRA, nil, &output)
        guard result == kCVReturnSuccess, let output,
              feed.copyFrame(into: output, after: 0, from: 150)?.sequence == 2,
              feed.copyFrame(into: output, after: 2, before: 300) == nil,
              feed.copyFrame(into: output, after: 2)?.timestamp == 301,
              feed.copyFrame(into: output, after: 3) == nil else {
            throw RecorderError("Could not read the \(display.title) fixture at full size.")
        }
        CVPixelBufferLockBaseAddress(output, .readOnly)
        defer { CVPixelBufferUnlockBaseAddress(output, .readOnly) }
        let stride = CVPixelBufferGetBytesPerRow(output)
        let data = CVPixelBufferGetBaseAddress(output)!.assumingMemoryBound(to: UInt8.self)
        let base = display == .main ? 70 : 180
        guard Int(data[4]) == base + 40, Int(data[(height - 1) * stride + (width - 2) * 4]) == base else {
            throw RecorderError("The \(display.title) fixture is upside down or cropped.")
        }
    }

    static func makeAudio(at url: URL, seconds: Double) throws {
        let rate = 48_000.0
        let format = AVAudioFormat(standardFormatWithSampleRate: rate, channels: 2)!
        let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(rate * seconds))!
        buffer.frameLength = buffer.frameCapacity
        let samples = buffer.floatChannelData!
        for index in 0..<Int(buffer.frameLength) {
            let value = Float(sin(Double(index) * 2 * .pi * 440 / rate) * 0.1)
            samples[0][index] = value
            samples[1][index] = value
        }
        let sound = try AVAudioFile(forWriting: url, settings: [
            AVFormatIDKey: Int(kAudioFormatMPEG4AAC), AVSampleRateKey: rate, AVNumberOfChannelsKey: 2, AVEncoderBitRateKey: 128_000,
        ])
        try sound.write(from: buffer)
    }
}
