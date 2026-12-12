// Place completed render frames on a fixed 60 fps timeline using their host
// timestamps. A short queue lets the encoder pick the nearest ready frame.

import AVFoundation
import Foundation

func hostTime() -> CMTime {
    CMClockGetTime(CMClockGetHostTimeClock())
}

// All writer, frame selection, and timer state moves on queue after initialization.
final class VideoTake: @unchecked Sendable {
    private static let fps: Int32 = 60
    private static let halfFrame = CMTime(value: 1, timescale: fps * 2)
    private static let captureDelay = CMTime(value: 4, timescale: fps)
    private let queue = DispatchQueue(label: "edu.ece453.recorder.video", qos: .userInitiated)
    private let writer: AVAssetWriter
    private let input: AVAssetWriterInput
    private let adaptor: AVAssetWriterInputPixelBufferAdaptor
    private let feeds: [FrameSource]
    private let nativePixels: [CVPixelBuffer]
    private var requested: Set<DemoDisplay> = []
    private var source: RecordingLayout
    private var cut: (layout: RecordingLayout, at: UInt64?)?
    private var startTime = CMTime.invalid
    private var firstTimestamp: UInt64 = 0
    private var stopTimestamp: UInt64 = .max
    private var timer: DispatchSourceTimer?
    private var nextIndex: Int64 = 0
    private var endIndex: Int64?
    private var lastOutput: CVPixelBuffer?
    private var lastTimestamp: UInt64 = 0
    private var sequences: [UInt64] = [0, 0]
    private var spareBuffer: CVPixelBuffer?
    private let onFailure: (Error) -> Void

    init(in directory: URL, feeds: [FrameSource], source: RecordingLayout, onFailure: @escaping (Error) -> Void) throws {
        self.feeds = feeds
        self.source = source
        self.onFailure = onFailure
        nativePixels = try DemoDisplay.allCases.map { display in
            var buffer: CVPixelBuffer?
            let status = CVPixelBufferCreate(nil, display.width, display.height, kCVPixelFormatType_32BGRA, nil, &buffer)
            guard status == kCVReturnSuccess, let buffer else {
                throw RecorderError("Could not create the \(display.title) capture buffer.")
            }
            return buffer
        }
        writer = try AVAssetWriter(outputURL: directory.appendingPathComponent("video.mp4"), fileType: .mp4)
        let settings: [String: Any] = [
            AVVideoCodecKey: AVVideoCodecType.h264,
            AVVideoWidthKey: RecordingLayout.width,
            AVVideoHeightKey: RecordingLayout.height,
            AVVideoCompressionPropertiesKey: [
                AVVideoAverageBitRateKey: 16_000_000,
                AVVideoExpectedSourceFrameRateKey: Self.fps,
                AVVideoAllowFrameReorderingKey: false,
            ],
        ]
        input = AVAssetWriterInput(mediaType: .video, outputSettings: settings)
        input.expectsMediaDataInRealTime = true
        input.mediaTimeScale = 60_000
        adaptor = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: input, sourcePixelBufferAttributes: [
            kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
            kCVPixelBufferWidthKey as String: RecordingLayout.width,
            kCVPixelBufferHeightKey as String: RecordingLayout.height,
        ])
        guard writer.canAdd(input) else { throw RecorderError("The H.264 encoder is unavailable.") }
        writer.add(input)
        guard writer.startWriting() else { throw writer.error ?? RecorderError("Could not start the video file.") }
        writer.startSession(atSourceTime: .zero)
        requestFeeds(Set(source.displays))
    }

    func select(_ next: RecordingLayout, at time: CMTime? = nil) {
        queue.async {
            self.cut = self.source == next ? nil : (next, time.map(CMClockConvertHostTimeToSystemUnits))
            self.requestFeeds(Set(self.source.displays + next.displays))
        }
    }

    func start(at time: CMTime) {
        queue.async {
            self.startTime = time
            self.firstTimestamp = CMClockConvertHostTimeToSystemUnits(time)
            let wait = max(0, CMTimeGetSeconds(time - hostTime()))
            let timer = DispatchSource.makeTimerSource(queue: self.queue)
            timer.schedule(deadline: .now() + wait, repeating: .milliseconds(4),
                           leeway: .milliseconds(1))
            timer.setEventHandler { [weak self] in self?.writeFrames() }
            self.timer = timer
            timer.resume()
        }
    }

    private func writeFrames() {
        if writer.status == .failed {
            timer?.cancel()
            onFailure(writer.error ?? RecorderError("The video encoder stopped."))
            return
        }
        guard startTime.isValid, let pool = adaptor.pixelBufferPool else { return }
        let readyThrough = hostTime() - Self.captureDelay
        for _ in 0..<FrameSource.slots {
            let presentation = CMTime(value: nextIndex, timescale: Self.fps)
            let target = startTime + presentation
            guard nextIndex < (endIndex ?? .max), target <= readyThrough, input.isReadyForMoreMediaData else {
                return
            }
            let captured = nextFrame(at: target)
            if let (layout, frame) = captured {
                if spareBuffer == nil {
                    CVPixelBufferPoolCreatePixelBuffer(nil, pool, &spareBuffer)
                }
                guard let buffer = spareBuffer, layout.draw(nativePixels, into: buffer) else {
                    timer?.cancel()
                    onFailure(RecorderError("Could not compose the recording frame."))
                    return
                }
                guard adaptor.append(buffer, withPresentationTime: presentation) else { return }
                lastOutput = buffer
                spareBuffer = nil
                if source != layout {
                    source = layout
                    cut = nil
                    requestFeeds(Set(layout.displays))
                }
                lastTimestamp = frame.timestamp
                sequences[layout.clock.rawValue] = frame.sequence
            } else {
                // A stalled renderer holds its last picture for this output slot.
                guard let lastOutput, adaptor.append(lastOutput, withPresentationTime: presentation) else { return }
            }
            nextIndex += 1
        }
    }

    private func nextFrame(at target: CMTime) -> (RecordingLayout, FrameSource.Frame)? {
        let earliest = max(firstTimestamp, lastTimestamp + 1)
        let latest = min(stopTimestamp, CMClockConvertHostTimeToSystemUnits(target + Self.halfFrame) + 1)
        if let cut {
            let targetTime = CMClockConvertHostTimeToSystemUnits(target)
            if let at = cut.at {
                if targetTime >= at {
                    // The new feed is armed ahead of the edit. Its closest
                    // picture can be just before the edit on its own clock.
                    let begin = CMClockConvertHostTimeToSystemUnits(target - CMTime(value: 1, timescale: Self.fps))
                    if let frame = capture(cut.layout, from: max(firstTimestamp, begin), before: latest) {
                        return frame
                    }
                }
            } else if let frame = capture(cut.layout, from: firstTimestamp, before: latest) {
                return frame
            }
        }
        let frame = capture(source, from: earliest, before: latest)
        if frame != nil || lastOutput != nil { return frame }
        // At the start, use the first available picture when the preview needed
        // an extra refresh to start returning pixels.
        let firstEnd = min(stopTimestamp, CMClockConvertHostTimeToSystemUnits(target + Self.captureDelay))
        return capture(source, from: earliest, before: firstEnd, newest: false)
    }

    private func capture(_ layout: RecordingLayout, from start: UInt64,
                         before end: UInt64, newest: Bool = true) -> (RecordingLayout, FrameSource.Frame)? {
        let clock = layout.clock.rawValue
        guard let frame = feeds[clock].copyFrame(into: nativePixels[clock], after: sequences[clock],
                                                 from: start, before: end, newest: newest) else { return nil }
        if layout == .both {
            let second = DemoDisplay.second.rawValue
            let limit = sequences[second] == 0 ? end : min(frame.timestamp + 1, end)
            if let companion = feeds[second].copyFrame(into: nativePixels[second], after: sequences[second],
                                                       from: firstTimestamp, before: limit, newest: true) {
                sequences[second] = companion.sequence
            }
            if sequences[second] == 0 { return nil }
        }
        return (layout, frame)
    }

    func finish(at time: CMTime) async throws -> URL {
        try await withCheckedThrowingContinuation { continuation in
            queue.async {
                self.stopTimestamp = CMClockConvertHostTimeToSystemUnits(time)
                let length = CMTimeConvertScale(time - self.startTime, timescale: Self.fps, method: .roundTowardZero)
                self.endIndex = max(self.nextIndex, max(1, length.value))
                let deadline = DispatchTime.now() + .milliseconds(750)
                self.finishWhenDrained(deadline: deadline, continuation: continuation)
            }
        }
    }

    private func finishWhenDrained(deadline: DispatchTime, continuation: CheckedContinuation<URL, Error>) {
        writeFrames()
        if writer.status == .writing, nextIndex < (endIndex ?? 0), .now() < deadline {
            queue.asyncAfter(deadline: .now() + .milliseconds(8)) {
                self.finishWhenDrained(deadline: deadline, continuation: continuation)
            }
            return
        }
        timer?.cancel()
        timer = nil
        requestFeeds([])
        guard writer.status == .writing, nextIndex > 0 else {
            let error = writer.error ?? RecorderError("The take ended before a video frame was captured.")
            if writer.status == .writing { writer.cancelWriting() }
            continuation.resume(throwing: error)
            return
        }
        writer.endSession(atSourceTime: CMTime(value: nextIndex, timescale: Self.fps))
        input.markAsFinished()
        writer.finishWriting {
            if self.writer.status == .completed {
                continuation.resume(returning: self.writer.outputURL)
            } else {
                continuation.resume(throwing: self.writer.error ?? RecorderError("Could not finish writing video."))
            }
        }
    }

    func cancel() {
        queue.async {
            self.timer?.cancel()
            self.requestFeeds([])
            if self.writer.status == .writing { self.writer.cancelWriting() }
        }
    }

    private func requestFeeds(_ displays: Set<DemoDisplay>) {
        for display in requested.subtracting(displays) {
            feeds[display.rawValue].requestFrames(false)
        }
        for display in displays.subtracting(requested) {
            sequences[display.rawValue] = 0
            feeds[display.rawValue].requestFrames(true)
        }
        requested = displays
    }
}

// Normalize selected files to AAC, then mux the H.264 video and narration
// without re-encoding the video. The narration stops at the end of the take.
func exportTake(video: URL, audio: URL, importFile: Bool, to destination: URL) async throws {
    let movie = AVURLAsset(url: video)
    guard let picture = try await movie.loadTracks(withMediaType: .video).first else {
        throw RecorderError("The take has no video track.")
    }
    let pictureRange = try await picture.load(.timeRange)
    var sound = AVURLAsset(url: audio)
    if importFile {
        guard let track = try await sound.loadTracks(withMediaType: .audio).first,
              let encoder = AVAssetExportSession(asset: sound, presetName: AVAssetExportPresetAppleM4A) else {
            throw RecorderError("Could not read the selected narration.")
        }
        let range = try await track.load(.timeRange)
        encoder.timeRange = CMTimeRange(start: range.start, duration: min(range.duration, pictureRange.duration))
        let aac = video.deletingLastPathComponent().appendingPathComponent("narration.m4a")
        try await encoder.export(to: aac, as: .m4a)
        sound = AVURLAsset(url: aac)
    }
    guard let voice = try await sound.loadTracks(withMediaType: .audio).first else {
        throw RecorderError("The take has no narration track.")
    }
    let voiceRange = try await voice.load(.timeRange)
    let composition = AVMutableComposition()
    guard let videoTrack = composition.addMutableTrack(withMediaType: .video, preferredTrackID: kCMPersistentTrackID_Invalid),
          let audioTrack = composition.addMutableTrack(withMediaType: .audio, preferredTrackID: kCMPersistentTrackID_Invalid) else {
        throw RecorderError("Could not create the MP4 tracks.")
    }
    try videoTrack.insertTimeRange(pictureRange, of: picture, at: .zero)
    let narration = CMTimeRange(start: voiceRange.start, duration: min(voiceRange.duration, pictureRange.duration))
    try audioTrack.insertTimeRange(narration, of: voice, at: .zero)
    guard let export = AVAssetExportSession(asset: composition, presetName: AVAssetExportPresetPassthrough) else {
        throw RecorderError("Could not prepare the MP4 export.")
    }
    export.shouldOptimizeForNetworkUse = true
    try await export.export(to: destination, as: .mp4)
}
