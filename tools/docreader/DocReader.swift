// cpeditor-docreader: reads the text of a problem statement image or scanned PDF on the Mac itself
// (Apple Vision, no internet). CP Editor runs it from its app bundle and reads the JSON it prints:
//
//   { "tables": [ [ ["Sample Input", "Sample Output"], ["1\n10\n20", "30"] ] ],
//     "lines":  [ { "text": "...", "left": 0.1, "top": 0.2, "right": 0.5, "bottom": 0.22 } ] }
//
// Coordinates are 0...1 with y growing downwards. Pages of a PDF are stacked: page n covers top n...n+1.
// Tables come from Apple's document reader (macOS 26 and later); lines from the classic text recognizer.

import AppKit
import Foundation
import ImageIO
import PDFKit
import Vision

struct Line: Encodable {
    let text: String
    let left: Double
    let top: Double
    let right: Double
    let bottom: Double
}

struct Output: Encodable {
    var tables: [[[String]]] = []
    var lines: [Line] = []
}

func images(for url: URL) -> [CGImage] {
    if url.pathExtension.lowercased() == "pdf" {
        guard let document = PDFDocument(url: url) else { return [] }
        var result: [CGImage] = []
        for index in 0..<min(document.pageCount, 12) {
            guard let page = document.page(at: index) else { continue }
            let bounds = page.bounds(for: .mediaBox)
            // About 200 dpi: sharp enough for small sample text
            let scale: CGFloat = 200.0 / 72.0
            let size = NSSize(width: bounds.width * scale, height: bounds.height * scale)
            let image = page.thumbnail(of: size, for: .mediaBox)
            if let cg = image.cgImage(forProposedRect: nil, context: nil, hints: nil) {
                result.append(cg)
            }
        }
        return result
    }
    guard let source = CGImageSourceCreateWithURL(url as CFURL, nil),
          let image = CGImageSourceCreateImageAtIndex(source, 0, nil)
    else { return [] }
    return [image]
}

func recognizeLines(_ image: CGImage, page: Int) throws -> [Line] {
    let request = VNRecognizeTextRequest()
    request.recognitionLevel = .accurate
    request.usesLanguageCorrection = false // keep numbers and symbols exactly as printed
    try VNImageRequestHandler(cgImage: image, options: [:]).perform([request])
    return (request.results ?? []).compactMap { observation in
        guard let text = observation.topCandidates(1).first?.string else { return nil }
        let box = observation.boundingBox // origin at the bottom left
        return Line(text: text,
                    left: Double(box.minX),
                    top: Double(page) + 1.0 - Double(box.maxY),
                    right: Double(box.maxX),
                    bottom: Double(page) + 1.0 - Double(box.minY))
    }
}

#if compiler(>=6.2)
@available(macOS 26.0, *)
func recognizeTables(_ image: CGImage) async -> [[[String]]] {
    do {
        let request = RecognizeDocumentsRequest()
        let observations = try await request.perform(on: image)
        guard let document = observations.first?.document else { return [] }
        return document.tables.map { table in
            table.rows.map { row in row.map { $0.content.text.transcript } }
        }
    } catch {
        return []
    }
}
#endif

@main
struct DocReader {
    static func main() async {
        let arguments = CommandLine.arguments
        guard arguments.count == 2 else {
            FileHandle.standardError.write("usage: cpeditor-docreader <image or pdf>\n".data(using: .utf8)!)
            exit(2)
        }
        let url = URL(fileURLWithPath: arguments[1])
        let pages = images(for: url)
        if pages.isEmpty {
            FileHandle.standardError.write("cannot read \(url.path)\n".data(using: .utf8)!)
            exit(1)
        }

        var output = Output()
        for (index, image) in pages.enumerated() {
            #if compiler(>=6.2)
            if #available(macOS 26.0, *) {
                output.tables += await recognizeTables(image)
            }
            #endif
            if let lines = try? recognizeLines(image, page: index) {
                output.lines += lines
            }
        }

        let encoder = JSONEncoder()
        if let data = try? encoder.encode(output) {
            FileHandle.standardOutput.write(data)
        }
        exit(0)
    }
}
