// SPDX-License-Identifier: MIT
import AppKit
@main struct StatusCase {
    @MainActor static func main() throws {
        let image = StatusIcon.image()
        guard image.isTemplate, image.size == NSSize(width:16,height:16) else {
            throw Failure("Expected a 16 pt template, got \(image.size)")
        }
        for scale in [1,2,3] {
            let n = 16 * scale
            guard let pixels = NSBitmapImageRep(bitmapDataPlanes:nil, pixelsWide:n, pixelsHigh:n,
                bitsPerSample:8, samplesPerPixel:4, hasAlpha:true, isPlanar:false,
                colorSpaceName:.deviceRGB, bytesPerRow:0, bitsPerPixel:0),
                  let ctx = NSGraphicsContext(bitmapImageRep:pixels) else { throw Failure("bitmap") }
            NSGraphicsContext.saveGraphicsState()
            NSGraphicsContext.current = ctx
            ctx.cgContext.scaleBy(x: CGFloat(scale), y: CGFloat(scale))
            image.draw(at:.zero, from:.zero, operation:.sourceOver, fraction:1)
            NSGraphicsContext.restoreGraphicsState()
            var xs = [Int](), ys = [Int](), cover = 0.0
            for y in 0..<n { for x in 0..<n {
                let a = pixels.colorAt(x:x,y:y)!.alphaComponent
                cover += a
                if a > 0.1 { xs.append(x); ys.append(y) }
            }}
            guard let l = xs.min(), let r = xs.max(), let t = ys.min(), let b = ys.max(),
                (r-l+1) <= 14*scale, (b-t+1) <= 12*scale, abs(l+r+1-n) <= 1, abs(b+t+1-n) <= 2*scale,
                cover > 37*Double(scale*scale), cover < 81*Double(scale*scale) else {
                    throw Failure("Visual bounds @\(scale)x \(xs.min() ?? 0)..\(xs.max() ?? 0), \(ys.min() ?? 0)..\(ys.max() ?? 0), fill \(cover)")
            }
            print("PASS @\(scale)x, \(r-l+1)×\(b-t+1) px, \(Int(cover/Double(scale*scale))) pt²")
        }
    }
    struct Failure: Error { let why:String; init(_ s:String) { why=s } }
}
