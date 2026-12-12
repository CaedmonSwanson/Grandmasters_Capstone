/*
 * talk_words.swift - the old show's words, searched for in pictures of the talk.
 *
 * On its SYSTEM slides the talk hides the scene's own panel and strip, and on its RFID slides the
 * scene's two toggle buttons (deck_hw.md 2.4 and 2.12, CONTRACT.md 5.16): their words are the old
 * show's, and several are false in the talk ("Click a PCB to open its animation", but a click never
 * jumps; "push the dial to pause", but the dial's push moves nothing; "[C] CLOUD", but C opens SOURCE
 * CODE). This tool reads each picture with this Mac's own text recognition (Apple's Vision framework:
 * on the machine, no network, no window) and fails when one of those words is in it. With --expect it
 * checks the other way round, on pictures of the old show: each word named must be read there, which
 * proves the recognition reads that type at its size and colour. make check_talk_words runs both
 * (visual_lab/talk/mk/hw-scene.rules.mk).
 *
 *   build/talk_words PICTURE...                 status 1 when a picture holds one of the old words
 *   build/talk_words --expect PICTURE WORD...   status 1 when a word is not read in the picture
 *   build/talk_words --lines PICTURE...         every line the recognition reads (to see what it sees)
 *
 * A word is found when one line read holds it, letter for letter (a run of spaces counts as one).
 * The recognition drops a button's bracketed key ("[C] CLOUD" is read "CLOUD"), so that word is
 * listed alone too. Status 2: a picture that cannot be read, or a mistake in the command.
 */
import Foundation
import ImageIO
import Vision

/* What the talk hides, and where each word comes from in the old show. */
let oldWords: [(word: String, from: String)] = [
    ("SIGNAL PATH", "the SYSTEM scene's panel: ECE453 / SIGNAL PATH (system_scene.c, hud)"),
    ("Click a PCB", "its strip: Click a PCB to open its animation (a click never jumps in the talk)"),
    ("open its animation", "the same line"),
    ("rail distribution", "its strip on the power board"),
    ("source-frame sampling", "its strip on the VGA adapter"),
    ("CONTROL BOARD / LIVE SIGNALS", "its strip on the input board"),
    ("press SW400, SW900", "the input board's line: Turn the dial / press SW400, SW900 / push the dial to pause"),
    ("push the dial to pause", "the same line (the dial's push moves nothing in the talk)"),
    ("No KitProg3 serial port", "the input board's line with no board (sensor_live.c)"),
    ("LAB_BOARD_PORT names one", "the same line"),
    ("RJ45 SPI", "the strip's old link words (the link is a UART at 115200)"),
    ("RJ45 / SPI", "the cable's old label"),
    ("[C] CLOUD", "the RFID scene's toggle (C opens SOURCE CODE in the talk; rfid.c)"),
    ("CLOUD", "the same button, as the recognition reads it"),
    ("[F] LINES", "the RFID scene's other toggle (its key is off in the talk)"),
]

/* The lines of text Vision reads in a picture, each with its runs of white space made one space;
 * nil when the file is not a picture it can read. */
func linesRead(_ path: String) -> [String]? {
    guard let source = CGImageSourceCreateWithURL(URL(fileURLWithPath: path) as CFURL, nil),
          let image = CGImageSourceCreateImageAtIndex(source, 0, nil) else { return nil }
    let request = VNRecognizeTextRequest()
    request.recognitionLevel = .accurate
    request.usesLanguageCorrection = false        /* the words as drawn, not as a dictionary would have them */
    do { try VNImageRequestHandler(cgImage: image, options: [:]).perform([request]) } catch { return nil }
    return (request.results ?? []).compactMap { $0.topCandidates(1).first?.string }
        .map { $0.split(whereSeparator: { $0.isWhitespace }).joined(separator: " ") }
}

func holds(_ lines: [String], _ word: String) -> Bool { lines.contains { $0.contains(word) } }

func fail(_ text: String, status: Int32) -> Never {
    FileHandle.standardError.write((text + "\n").data(using: .utf8)!)
    exit(status)
}

let args = Array(CommandLine.arguments.dropFirst())
if args.isEmpty { fail("usage: talk_words PICTURE... | --expect PICTURE WORD... | --lines PICTURE...", status: 2) }

if args[0] == "--lines" {
    for path in args.dropFirst() {
        guard let lines = linesRead(path) else { fail("talk_words: cannot read \(path)", status: 2) }
        print("== \(path)")
        lines.forEach { print($0) }
    }
} else if args[0] == "--expect" {
    guard args.count >= 3 else { fail("talk_words --expect PICTURE WORD...", status: 2) }
    let path = args[1]
    guard let lines = linesRead(path) else { fail("talk_words: cannot read \(path)", status: 2) }
    var missing: [String] = []
    for word in args.dropFirst(2) {
        if !oldWords.contains(where: { $0.word == word }) { fail("talk_words: \"\(word)\" is not in the list of old words", status: 2) }
        if !holds(lines, word) { missing.append(word) }
    }
    let name = (path as NSString).lastPathComponent
    if missing.isEmpty {
        print("talk_words: \(name) (the old show): \(args.count - 2) of its words read, as they must be")
    } else {
        missing.forEach { print("talk_words: FAIL: \(name) (the old show) should show \"\($0)\"; the recognition did not read it") }
        print("talk_words: what it read there: " + lines.joined(separator: " | "))
        exit(1)
    }
} else {
    var found = 0
    for path in args {
        guard let lines = linesRead(path) else { fail("talk_words: cannot read \(path)", status: 2) }
        let hits = oldWords.filter { holds(lines, $0.word) }
        let name = (path as NSString).lastPathComponent
        if hits.isEmpty { print("talk_words: \(name): none of the old words (\(lines.count) lines read)") }
        for hit in hits { print("talk_words: FAIL: \(name) shows \"\(hit.word)\": \(hit.from)") }
        found += hits.count
    }
    print("talk_words: \(args.count) pictures, \(found) old words found")
    if found > 0 { exit(1) }
}
