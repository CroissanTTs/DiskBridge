// SPDX-License-Identifier: MIT
// Synthetic interoperability samples only. No camera, microphone or photo access.
import AppKit
import AVFoundation

enum SampleError: Error { case invalidImage, encoder, buffer, timeout }
let base = URL(fileURLWithPath: CommandLine.arguments[1], isDirectory: true)
let pictures = base.appendingPathComponent("01 照片 📷")
let movies = base.appendingPathComponent("02 影像")
let width = 640, height = 360

func pixels(_ start: UnsafeMutableRawPointer, stride: Int, index: Int) {
    for row in 0..<height {
        let line = (start + row * stride).assumingMemoryBound(to: UInt8.self)
        for col in 0..<width {
            line[col * 4] = UInt8(truncatingIfNeeded: col + index * 11)
            line[col * 4 + 1] = UInt8(truncatingIfNeeded: row + index * 17)
            line[col * 4 + 2] = UInt8(truncatingIfNeeded: col ^ row)
            line[col * 4 + 3] = 255
        }
    }
}

func stills() throws {
    guard let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: width, pixelsHigh: height,
                                        bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
                                        colorSpaceName: .deviceRGB, bytesPerRow: width * 4, bitsPerPixel: 32),
          let data = bitmap.bitmapData else { throw SampleError.invalidImage }
    pixels(data, stride: bitmap.bytesPerRow, index: 1)
    let formats: [(NSBitmapImageRep.FileType, String)] = [(.jpeg, "旅行 0001.jpg"), (.png, "图案.png"),
        (.tiff, "扫描件.tiff"), (.jpeg2000, "照片.jp2"), (.bmp, "原始位图.bmp"), (.gif, "单帧示例.gif")]
    for (type, name) in formats {
        guard let blob = bitmap.representation(using: type, properties: [:]),
              NSImage(data: blob) != nil else { throw SampleError.invalidImage }
        try blob.write(to: pictures.appendingPathComponent(name), options: .withoutOverwriting)
    }
    let output = base.appendingPathComponent("04 文档/扫描文件.pdf")
    var box = CGRect(x: 0, y: 0, width: width, height: height)
    guard let pdf = CGContext(output as CFURL, mediaBox: &box, nil),
          let image = bitmap.cgImage else { throw SampleError.invalidImage }
    pdf.beginPDFPage(nil)
    pdf.draw(image, in: box)
    pdf.endPDFPage()
    pdf.closePDF()
}

func video(_ name: String, _ format: AVFileType) throws {
    let writer = try AVAssetWriter(outputURL: movies.appendingPathComponent(name), fileType: format)
    let track = AVAssetWriterInput(mediaType: .video, outputSettings: [
        AVVideoCodecKey: AVVideoCodecType.h264, AVVideoWidthKey: width, AVVideoHeightKey: height])
    let adaptor = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: track, sourcePixelBufferAttributes: [
        kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
        kCVPixelBufferWidthKey as String: width, kCVPixelBufferHeightKey as String: height])
    guard writer.canAdd(track) else { throw SampleError.encoder }
    writer.add(track)
    guard writer.startWriting() else { throw writer.error ?? SampleError.encoder }
    writer.startSession(atSourceTime: .zero)
    guard let pool = adaptor.pixelBufferPool else { throw SampleError.buffer }
    let deadline = Date().addingTimeInterval(30)
    for frame in 0..<24 {
        while !track.isReadyForMoreMediaData {
            guard writer.status == .writing, deadline > Date() else { throw writer.error ?? SampleError.timeout }
            Thread.sleep(forTimeInterval: 0.01)
        }
        var temp: CVPixelBuffer?
        guard CVPixelBufferPoolCreatePixelBuffer(nil, pool, &temp) == kCVReturnSuccess,
              let buffer = temp, CVPixelBufferLockBaseAddress(buffer, []) == kCVReturnSuccess
        else { throw SampleError.buffer }
        guard let start = CVPixelBufferGetBaseAddress(buffer) else {
            CVPixelBufferUnlockBaseAddress(buffer, [])
            throw SampleError.buffer
        }
        pixels(start, stride: CVPixelBufferGetBytesPerRow(buffer), index: frame)
        CVPixelBufferUnlockBaseAddress(buffer, [])
        guard adaptor.append(buffer, withPresentationTime: CMTime(value: Int64(frame), timescale: 24))
        else { throw writer.error ?? SampleError.encoder }
    }
    track.markAsFinished()
    let done = DispatchSemaphore(value: 0)
    writer.finishWriting { done.signal() }
    guard done.wait(timeout: .now() + 30) == .success, writer.status == .completed
    else { throw writer.error ?? SampleError.encoder }
}

do {
    try stills()
    try video("家庭.mp4", .mp4)
    try video("测试.mov", .mov)
    try video("封装.m4v", .m4v)
} catch {
    FileHandle.standardError.write(Data("Media samples: \(error)\n".utf8))
    exit(1)
}
