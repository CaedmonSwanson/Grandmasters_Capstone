// The recorder controls stay above the two ordinary talk windows. The app
// owns the current take and saves its video and chosen audio as one MP4.

import AppKit
import AVFoundation
import UniformTypeIdentifiers

@main
@MainActor
final class RecorderApp: NSObject, NSApplicationDelegate, NSWindowDelegate {
    private enum State { case idle, starting, recording, saving }
    private let window = NSPanel(contentRect: NSRect(x: 0, y: 0, width: 635, height: 119),
                                 styleMask: [.titled, .closable, .utilityWindow],
                                 backing: .buffered, defer: false)
    private let displays = NSSegmentedControl(labels: RecordingLayout.allCases.map(\.title), trackingMode: .selectOne, target: nil, action: nil)
    private let audio = NSSegmentedControl(labels: ["Microphone", "Audio File"], trackingMode: .selectOne, target: nil, action: nil)
    private let inputs = NSPopUpButton(frame: .zero, pullsDown: false)
    private let chooseAudio = NSButton(title: "Choose .m4a…", target: nil, action: nil)
    private let folder = NSButton(title: "Save to…", target: nil, action: nil)
    private let record = NSButton(title: "Record", target: nil, action: nil)
    private let time = NSTextField(labelWithString: "00:00")
    private let status = NSTextField(labelWithString: "Starting both previews…")
    private var state = State.idle
    private var source = RecordingLayout.main
    private var devices = [AVCaptureDevice]()
    private var deviceID: String?
    private var deviceName: String?
    private var audioURL: URL?
    private var outputFolder = FileManager.default.homeDirectoryForCurrentUser
        .appendingPathComponent("Documents/ECE453/Final Video", isDirectory: true)
    private var session: URL?
    private var feeds = [FrameSource]()
    private var preview: Process?
    private var previewPipe: Pipe?
    private var previewsReady = false
    private var take: VideoTake?
    private var microphone: Microphone?
    private var player: AVAudioPlayer?
    private var takeFolder: URL?
    private var takeStart = CMTime.zero
    private var healthTimer: Timer?
    private var activity: NSObjectProtocol?
    private var terminateWhenSaved = false

    static func main() {
        let app = NSApplication.shared
        let delegate = RecorderApp()
        app.delegate = delegate
        app.setActivationPolicy(.regular)
        app.run()
        withExtendedLifetime(delegate) {}
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        buildWindow()
        refreshInputs()
        do { try startPreviews() }
        catch { message(error.localizedDescription) }
        healthTimer = Timer.scheduledTimer(timeInterval: 0.25, target: self, selector: #selector(update),
                                           userInfo: nil, repeats: true)
        window.orderFrontRegardless()
        refresh()
    }

    private func buildWindow() {
        window.title = "ECE453 Demo Recorder"
        window.delegate = self
        window.isFloatingPanel = true
        window.hidesOnDeactivate = false
        window.level = .floating
        if let screen = NSScreen.main {
            let work = screen.visibleFrame
            window.setFrameTopLeftPoint(NSPoint(x: work.midX - window.frame.width / 2, y: work.maxY - 7))
        }

        displays.target = self
        displays.action = #selector(changeDisplay)
        displays.selectedSegment = 0
        audio.target = self
        audio.action = #selector(changeAudio)
        audio.selectedSegment = 0
        inputs.target = self
        inputs.action = #selector(changeInput)
        chooseAudio.target = self
        chooseAudio.action = #selector(pickAudio)
        folder.target = self
        folder.action = #selector(pickFolder)
        record.target = self
        record.action = #selector(recordOrStop)
        record.bezelStyle = .rounded
        time.font = .monospacedDigitSystemFont(ofSize: 15, weight: .medium)
        status.font = .systemFont(ofSize: 12)
        status.lineBreakMode = .byTruncatingMiddle

        let spacer = NSView()
        spacer.setContentHuggingPriority(.defaultLow, for: .horizontal)
        let top = NSStackView(views: [NSTextField(labelWithString: "Record display"), displays, spacer, time, record])
        let second = NSStackView(views: [audio, inputs, chooseAudio, folder])
        for row in [top, second] {
            row.orientation = .horizontal
            row.alignment = .centerY
            row.spacing = 10
        }
        let content = NSStackView(views: [top, second, status])
        content.orientation = .vertical
        content.alignment = .leading
        content.spacing = 10
        content.translatesAutoresizingMaskIntoConstraints = false
        let view = NSView()
        window.contentView = view
        view.addSubview(content)
        NSLayoutConstraint.activate([
            content.leadingAnchor.constraint(equalTo: view.leadingAnchor, constant: 16),
            content.trailingAnchor.constraint(equalTo: view.trailingAnchor, constant: -16),
            content.centerYAnchor.constraint(equalTo: view.centerYAnchor),
            top.widthAnchor.constraint(equalTo: content.widthAnchor),
            status.widthAnchor.constraint(equalTo: content.widthAnchor),
            record.widthAnchor.constraint(greaterThanOrEqualToConstant: 110),
            inputs.widthAnchor.constraint(equalToConstant: 260),
            chooseAudio.widthAnchor.constraint(equalToConstant: 260),
        ])
        let menu = NSMenu()
        let appItem = NSMenuItem()
        menu.addItem(appItem)
        let appMenu = NSMenu()
        appMenu.addItem(withTitle: "Quit Demo Recorder", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        appItem.submenu = appMenu
        NSApp.mainMenu = menu
    }

    private func startPreviews() throws {
        let dir = URL(fileURLWithPath: "/tmp").appendingPathComponent("ece453-recorder-" + UUID().uuidString)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: false,
                                                attributes: [.posixPermissions: 0o700])
        session = dir
        feeds = try DemoDisplay.allCases.map { try FrameSource($0, in: dir) }
        let args = CommandLine.arguments
        let root = Bundle.main.bundleURL.deletingLastPathComponent().deletingLastPathComponent()
        let child = Process()
        child.executableURL = URL(fileURLWithPath: args.count > 2 ? args[1] : "/usr/bin/python3")
        child.arguments = [args.count > 2 ? args[2] : root.appendingPathComponent("platform/talk_recorder.py").path,
                           "--previews", dir.path]
        child.standardOutput = FileHandle.nullDevice
        child.standardError = FileHandle.nullDevice
        let pipe = Pipe()
        child.standardInput = pipe
        previewPipe = pipe
        child.terminationHandler = { [weak self] _ in
            Task { @MainActor in self?.previewsClosed() }
        }
        try child.run()
        preview = child
        activity = ProcessInfo.processInfo.beginActivity(options: [.userInitiated, .idleDisplaySleepDisabled],
                                                        reason: "Keep the presentation previews awake.")
    }

    private func previewsClosed() {
        previewsReady = false
        let detail = session.flatMap { try? String(contentsOf: $0.appendingPathComponent("preview-error"), encoding: .utf8) }
        let text = detail ?? "Presentation previews closed."
        if state == .recording { stop(note: text) }
        else if state == .idle { message(text) }
        refresh()
    }

    @objc private func update() {
        if !previewsReady, preview?.isRunning == true, !feeds.isEmpty, feeds.allSatisfy({ $0.ready }) {
            previewsReady = true
            message("Ready. Takes save to \(outputFolder.path).")
            refresh()
        }
        if state == .idle {
            refreshInputs()
        } else if state == .recording {
            let seconds = max(0, Int(CMTimeGetSeconds(hostTime() - takeStart)))
            time.stringValue = String(format: "%02d:%02d", seconds / 60, seconds % 60)
        }
    }

    private func refreshInputs() {
        let connected = audioInputs()
        guard devices.map(\.uniqueID) != connected.map(\.uniqueID) || inputs.numberOfItems == 0 else { return }
        devices = connected
        inputs.removeAllItems()
        for device in devices {
            inputs.addItem(withTitle: device.localizedName)
            inputs.lastItem?.representedObject = device.uniqueID
        }
        if let deviceID {
            if let item = inputs.itemArray.first(where: { ($0.representedObject as? String) == deviceID }) {
                inputs.select(item)
            } else {
                inputs.addItem(withTitle: "Reconnect \(deviceName ?? "microphone")")
                inputs.selectItem(at: inputs.numberOfItems - 1)
            }
        } else if let preferred = devices.first(where: { $0.localizedName.localizedCaseInsensitiveContains("AirPods Max") })
            ?? AVCaptureDevice.default(for: .audio) ?? devices.first {
            inputs.selectItem(at: devices.firstIndex { $0.uniqueID == preferred.uniqueID } ?? 0)
        }
        if inputs.numberOfItems == 0 { inputs.addItem(withTitle: "No microphone connected") }
        refresh()
    }

    private func refresh() {
        let idle = state == .idle
        let live = state == .recording
        audio.isEnabled = idle
        inputs.isHidden = audio.selectedSegment != 0
        chooseAudio.isHidden = !inputs.isHidden
        inputs.isEnabled = idle && !devices.isEmpty
        chooseAudio.isEnabled = idle
        chooseAudio.title = audioURL?.lastPathComponent ?? "Choose .m4a…"
        folder.isEnabled = idle
        folder.toolTip = outputFolder.path
        displays.isEnabled = idle || live
        record.isEnabled = live || (idle && previewsReady && (audio.selectedSegment == 0
            ? inputs.selectedItem?.representedObject is String : audioURL != nil))
        record.title = live ? "Stop Recording" : "Record"
        record.contentTintColor = live ? .systemRed : nil
    }

    private func message(_ text: String) {
        status.stringValue = text
        status.toolTip = text
    }

    @objc private func changeDisplay() {
        source = RecordingLayout(rawValue: displays.selectedSegment) ?? .main
        if state == .recording {
            take?.select(source)
            message("Recording \(source.title) • \(player == nil ? (deviceName ?? "Microphone") : (audioURL?.lastPathComponent ?? "Audio File"))")
        }
    }

    @objc private func changeAudio() {
        refresh()
        if audio.selectedSegment == 1 && audioURL == nil { pickAudio() }
    }

    @objc private func changeInput() {
        deviceID = inputs.selectedItem?.representedObject as? String
        deviceName = inputs.selectedItem?.title
        refresh()
    }

    @objc private func pickAudio() {
        NSApp.activate()
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [UTType(filenameExtension: "m4a") ?? .mpeg4Audio]
        panel.prompt = "Use Audio"
        panel.begin { [weak self] choice in
            guard let self, choice == .OK else { return }
            self.audioURL = panel.url
            self.audio.selectedSegment = 1
            self.refresh()
        }
    }

    @objc private func pickFolder() {
        NSApp.activate()
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.canCreateDirectories = true
        panel.directoryURL = outputFolder
        panel.prompt = "Use Folder"
        panel.begin { [weak self] choice in
            guard let self, choice == .OK, let url = panel.url else { return }
            self.outputFolder = url
            self.message("Takes save to \(url.path).")
            self.refresh()
        }
    }

    @objc private func recordOrStop() {
        if state == .recording { stop(); return }
        guard state == .idle else { return }
        state = .starting
        time.stringValue = "00:00"
        message(audio.selectedSegment == 0 ? "Starting microphone…" : "Preparing narration…")
        refresh()
        Task {
            do { try await startTake() }
            catch {
                take?.cancel()
                take = nil
                _ = try? await microphone?.finish()
                microphone = nil
                player = nil
                if let takeFolder { try? FileManager.default.removeItem(at: takeFolder) }
                takeFolder = nil
                state = .idle
                message(error.localizedDescription)
                refresh()
            }
            if terminateWhenSaved {
                if state == .recording { stop() }
                else { NSApp.reply(toApplicationShouldTerminate: true) }
            }
        }
    }

    private func startTake() async throws {
        let fileMode = audio.selectedSegment == 1
        var device: AVCaptureDevice?
        if !fileMode {
            guard let id = inputs.selectedItem?.representedObject as? String,
                  let chosen = devices.first(where: { $0.uniqueID == id }), chosen.isConnected else {
                throw RecorderError("Select a connected microphone.")
            }
            guard await AVCaptureDevice.requestAccess(for: .audio) else {
                throw RecorderError("Allow Demo Recorder in System Settings → Privacy & Security → Microphone.")
            }
            device = chosen
            deviceName = chosen.localizedName
        }
        let directory = outputFolder.appendingPathComponent(".ece453-take-" + UUID().uuidString)
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true,
                                                attributes: [.posixPermissions: 0o700])
        takeFolder = directory
        let failure: (Error) -> Void = { [weak self] error in
            Task { @MainActor in
                if self?.state == .recording { self?.stop(note: error.localizedDescription) }
            }
        }
        let video = try VideoTake(in: directory, feeds: feeds, source: source, onFailure: failure)
        take = video
        if let device {
            let mic = Microphone(onFailure: failure)
            takeStart = try await mic.start(device: device, file: directory.appendingPathComponent("voice.m4a"))
            microphone = mic
        } else if let audioURL {
            let narration = try AVAudioPlayer(contentsOf: audioURL)
            guard narration.prepareToPlay() else { throw RecorderError("Could not play this .m4a file.") }
            let lead = 0.1
            takeStart = hostTime() + CMTime(seconds: lead, preferredTimescale: 1_000_000)
            guard narration.play(atTime: narration.deviceCurrentTime + lead) else {
                throw RecorderError("Could not start narration playback.")
            }
            player = narration
        } else {
            throw RecorderError("Choose a .m4a file.")
        }
        guard previewsReady else { throw RecorderError("The presentation previews closed before recording began.") }
        video.start(at: takeStart)
        state = .recording
        message("Recording \(source.title) • \(device?.localizedName ?? audioURL?.lastPathComponent ?? "Audio File")")
        refresh()
    }

    private func stop(note: String? = nil) {
        guard state == .recording, let video = take, let directory = takeFolder else { return }
        let stopTime = hostTime()
        let fileMode = player != nil
        player?.stop()
        state = .saving
        message("Saving MP4…")
        refresh()
        Task {
            do {
                async let picture = video.finish(at: stopTime)
                let sound = try await microphone?.finish() ?? audioURL
                guard let sound else { throw RecorderError("The take has no narration file.") }
                let staged = directory.appendingPathComponent("finished.mp4")
                try await exportTake(video: picture, audio: sound, importFile: fileMode, to: staged)
                let stamp = Date().formatted(.iso8601.year().month().day().dateSeparator(.dash)
                    .time(includingFractionalSeconds: false).timeSeparator(.omitted).dateTimeSeparator(.space)
                    .timeZone(separator: .omitted))
                let name = "ECE453 Demo " + stamp
                var destination = outputFolder.appendingPathComponent(name + ".mp4")
                var number = 2
                while FileManager.default.fileExists(atPath: destination.path) {
                    destination = outputFolder.appendingPathComponent("\(name) \(number).mp4")
                    number += 1
                }
                try FileManager.default.moveItem(at: staged, to: destination)
                try? FileManager.default.removeItem(at: directory)
                message([note, "Saved \(destination.path)."].compactMap { $0 }.joined(separator: " "))
            } catch {
                message("\(error.localizedDescription) Take files: \(directory.path)")
            }
            take = nil
            microphone = nil
            player = nil
            takeFolder = nil
            state = .idle
            refresh()
            if terminateWhenSaved { NSApp.reply(toApplicationShouldTerminate: true) }
        }
    }

    func windowShouldClose(_ sender: NSWindow) -> Bool {
        NSApp.terminate(self)
        return false
    }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard state != .idle else { return .terminateNow }
        terminateWhenSaved = true
        if state == .recording { stop() }
        return .terminateLater
    }

    func applicationWillTerminate(_ notification: Notification) {
        healthTimer?.invalidate()
        if let activity { ProcessInfo.processInfo.endActivity(activity) }
        try? previewPipe?.fileHandleForWriting.close()
        if preview?.isRunning == true { preview?.waitUntilExit() }
        if let session { try? FileManager.default.removeItem(at: session) }
    }
}
