// Frame the native display pictures in a 1920 by 1080 recording.
// Each picture keeps its CRT aspect ratio, including in the two-display view.

import Accelerate
import CoreVideo

enum RecordingLayout: Int, CaseIterable {
    case main, second, both

    static let width = 1920
    static let height = 1080

    var title: String {
        switch self {
        case .main: "Main"
        case .second: "Second"
        case .both: "Both"
        }
    }

    var clock: DemoDisplay { self == .second ? .second : .main }
    var displays: [DemoDisplay] { self == .both ? [.second, .main] : [clock] }

    private func region(_ display: DemoDisplay) -> (x: Int, y: Int, width: Int, height: Int) {
        if self != .both { return (240, 0, 1440, 1080) }
        return display == .main ? (816, 135, 1080, 810) : (24, 252, 768, 576)
    }

    func draw(_ sources: [CVPixelBuffer], into output: CVPixelBuffer) -> Bool {
        guard CVPixelBufferLockBaseAddress(output, []) == kCVReturnSuccess else { return false }
        defer { CVPixelBufferUnlockBaseAddress(output, []) }
        guard let canvas = CVPixelBufferGetBaseAddress(output) else { return false }
        let stride = CVPixelBufferGetBytesPerRow(output)
        memset(canvas, 0, stride * Self.height)
        for display in displays {
            let source = sources[display.rawValue]
            guard CVPixelBufferLockBaseAddress(source, .readOnly) == kCVReturnSuccess else { return false }
            defer { CVPixelBufferUnlockBaseAddress(source, .readOnly) }
            guard let pixels = CVPixelBufferGetBaseAddress(source) else { return false }
            let rect = region(display)
            var input = vImage_Buffer(data: pixels, height: UInt(display.height), width: UInt(display.width),
                                      rowBytes: CVPixelBufferGetBytesPerRow(source))
            var target = vImage_Buffer(data: canvas + rect.y * stride + rect.x * 4, height: UInt(rect.height),
                                       width: UInt(rect.width), rowBytes: stride)
            guard vImageScale_ARGB8888(&input, &target, nil, vImage_Flags(kvImageNoFlags)) == kvImageNoError else {
                return false
            }
        }
        return true
    }
}
