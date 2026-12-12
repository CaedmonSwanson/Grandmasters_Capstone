// Capture AAC from a named macOS audio input. The selected device is bound
// to this session, and the first audio sample establishes the take's clock.

@preconcurrency import AVFoundation
import Foundation

func audioInputs() -> [AVCaptureDevice] {
    AVCaptureDevice.DiscoverySession(deviceTypes: [.microphone, .external], mediaType: .audio,
                                     position: .unspecified).devices.filter { $0.isConnected }
}

// Session operations and delegate state are serialized on queue.
final class Microphone: NSObject, AVCaptureFileOutputRecordingDelegate, @unchecked Sendable {
    private let queue = DispatchQueue(label: "edu.ece453.recorder.microphone")
    private let session = AVCaptureSession()
    private let output = AVCaptureAudioFileOutput()
    private var starting: CheckedContinuation<CMTime, Error>?
    private var stopping: CheckedContinuation<URL, Error>?
    private var result: Result<URL, Error>?
    private let onFailure: (Error) -> Void

    init(onFailure: @escaping (Error) -> Void) {
        self.onFailure = onFailure
    }

    func start(device: AVCaptureDevice, file: URL) async throws -> CMTime {
        try await withCheckedThrowingContinuation { continuation in
            queue.async {
                do {
                    guard device.isConnected else { throw RecorderError("Reconnect \(device.localizedName) and try again.") }
                    let input = try AVCaptureDeviceInput(device: device)
                    guard self.session.canAddInput(input) else {
                        throw RecorderError("Could not use \(device.localizedName) as a microphone.")
                    }
                    self.session.addInput(input)
                    guard self.session.canAddOutput(self.output) else {
                        throw RecorderError("Could not configure the microphone recorder.")
                    }
                    self.session.addOutput(self.output)
                    self.output.audioSettings = [AVFormatIDKey: Int(kAudioFormatMPEG4AAC)]
                    self.session.startRunning()
                    guard self.session.isRunning else {
                        throw RecorderError("Could not start \(device.localizedName).")
                    }
                    self.starting = continuation
                    self.output.startRecording(to: file, outputFileType: .m4a, recordingDelegate: self)
                    self.queue.asyncAfter(deadline: .now() + 10) { [weak self] in
                        guard let self, let pending = self.starting else { return }
                        self.starting = nil
                        self.output.stopRecording()
                        pending.resume(throwing: RecorderError("No audio arrived from the selected microphone."))
                    }
                } catch {
                    continuation.resume(throwing: error)
                }
            }
        }
    }

    func finish() async throws -> URL {
        try await withCheckedThrowingContinuation { continuation in
            queue.async {
                if let result = self.result {
                    continuation.resume(with: result)
                } else {
                    self.stopping = continuation
                    self.output.stopRecording()
                }
            }
        }
    }

    func fileOutput(_ output: AVCaptureFileOutput, didStartRecordingTo fileURL: URL, startPTS: CMTime,
                    from connections: [AVCaptureConnection]) {
        let fallback = hostTime()
        queue.async {
            let clock = CMClockGetHostTimeClock()
            let start = self.session.synchronizationClock.map { CMSyncConvertTime(startPTS, from: $0, to: clock) }
            self.starting?.resume(returning: start.flatMap { $0.isNumeric ? $0 : nil } ?? fallback)
            self.starting = nil
        }
    }

    func fileOutput(_ output: AVCaptureFileOutput, didFinishRecordingTo fileURL: URL,
                    from connections: [AVCaptureConnection], error: Error?) {
        queue.async {
            self.session.stopRunning()
            let result: Result<URL, Error> = error.map { .failure($0) } ?? .success(fileURL)
            self.result = result
            if let starting = self.starting {
                starting.resume(throwing: error ?? RecorderError("The microphone ended before the take began."))
                self.starting = nil
            } else if let stopping = self.stopping {
                stopping.resume(with: result)
                self.stopping = nil
            } else {
                self.onFailure(error ?? RecorderError("The microphone stopped."))
            }
        }
    }
}
