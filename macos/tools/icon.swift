// SPDX-License-Identifier: GPL-3.0-or-later
// Draw our own compass icon at each of the sizes required by iconutil.
import AppKit

let directory = URL(fileURLWithPath: CommandLine.arguments[1])
func draw(_ side: Int, _ scale: Int) throws {
    let pixels = side * scale
    let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: pixels, pixelsHigh: pixels,
                                  bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true,
                                  isPlanar: false, colorSpaceName: .deviceRGB,
                                  bytesPerRow: pixels * 4, bitsPerPixel: 32)!
    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: bitmap)
    let ctx = NSGraphicsContext.current!.cgContext
    ctx.scaleBy(x: CGFloat(pixels) / 1024, y: CGFloat(pixels) / 1024)
    let rect = NSRect(x: 80, y: 80, width: 864, height: 864)
    let body = NSBezierPath(roundedRect: rect, xRadius: 194, yRadius: 194)
    NSGradient(starting: NSColor(srgbRed: 0.15, green: 0.25, blue: 0.31, alpha: 1),
               ending: NSColor(srgbRed: 0.03, green: 0.07, blue: 0.12, alpha: 1))!.draw(in: body, angle: -70)
    let pale = NSColor(srgbRed: 0.85, green: 0.92, blue: 0.90, alpha: 1)
    let red = NSColor(srgbRed: 1, green: 0.28, blue: 0.22, alpha: 1)
    ctx.translateBy(x: 512, y: 512)
    pale.withAlphaComponent(0.72).setStroke()
    let ring = NSBezierPath(ovalIn: NSRect(x: -278, y: -278, width: 556, height: 556))
    ring.lineWidth = pixels > 32 ? 13 : 27
    ring.stroke()
    for step in 0..<32 {
        if step % 8 == 0 || pixels >= 64 {
            let arm = NSBezierPath()
            arm.move(to: NSPoint(x: 0, y: step % 8 == 0 ? 242 : 292))
            arm.line(to: NSPoint(x: 0, y: step % 8 == 0 ? 355 : 316))
            arm.lineWidth = step % 8 == 0 ? 24 : 10
            arm.stroke()
        }
        ctx.rotate(by: .pi / 16)
    }
    ctx.rotate(by: -.pi / 6)
    for color in [red, pale] {
        color.setFill()
        let needle = NSBezierPath()
        needle.move(to: NSPoint(x: 0, y: 366))
        needle.line(to: NSPoint(x: 119, y: -30))
        needle.line(to: NSPoint(x: 0, y: 20))
        needle.line(to: NSPoint(x: -119, y: -30))
        needle.close()
        needle.fill()
        ctx.rotate(by: .pi)
    }
    NSGraphicsContext.restoreGraphicsState()
    let name = "icon_\(side)x\(side)" + (scale == 2 ? "@2x" : "") + ".png"
    try bitmap.representation(using: .png, properties: [:])!.write(to: directory.appendingPathComponent(name))
}
for side in [16, 32, 128, 256, 512] {
    for scale in 1...2 { try draw(side, scale) }
}
