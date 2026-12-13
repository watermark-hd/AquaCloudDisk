// アイコンの絵を描く（Apple silicon Mac 側で実行。直接は使わず tools/make_icon.py から呼ぶ）
//   swift draw_icon.swift 出力先フォルダ
// 各サイズの生 RGBA（非乗算）と、確認用・Leopard 用の PNG を書き出す
import Cocoa

func color(_ r: CGFloat, _ g: CGFloat, _ b: CGFloat, _ a: CGFloat = 1) -> CGColor {
    return CGColor(srgbRed: r, green: g, blue: b, alpha: a)
}
let space = CGColorSpace(name: CGColorSpace.sRGB)!

// 座標は 128x128 を基準にする
func cloud() -> CGPath {
    func e(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat) -> CGPath {
        return CGPath(ellipseIn: CGRect(x: x, y: y, width: w, height: h), transform: nil)
    }
    var p = CGPath(roundedRect: CGRect(x: 6, y: 22, width: 116, height: 46), cornerWidth: 23, cornerHeight: 23, transform: nil)
    p = p.union(e(17, 38, 46, 46))
    p = p.union(e(38, 40, 62, 62))
    return p.union(e(80, 34, 38, 38))
}

// 上向き・下向きの矢印
func arrow(_ cx: CGFloat, up: Bool, _ bold: Bool) -> CGPath {
    let half: CGFloat = bold ? 17 : 13, stem: CGFloat = bold ? 6.5 : 5
    let lo: CGFloat = bold ? 28 : 33, hi: CGFloat = bold ? 76 : 75, head: CGFloat = bold ? 20 : 17
    let p = CGMutablePath()
    let tip = up ? hi : lo, neck = up ? hi - head : lo + head, end = up ? lo : hi
    p.move(to: CGPoint(x: cx, y: tip))
    for (x, y) in [(half, neck), (stem, neck), (stem, end), (-stem, end), (-stem, neck), (-half, neck)] {
        p.addLine(to: CGPoint(x: cx + x, y: y))
    }
    p.closeSubpath()
    return p
}

func draw(_ n: Int) -> CGContext {
    let c = CGContext(data: nil, width: n, height: n, bitsPerComponent: 8, bytesPerRow: n * 4, space: space,
                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    let s = CGFloat(n) / 128, small = n <= 32
    c.interpolationQuality = .high
    c.scaleBy(x: s, y: s)
    let body = cloud()
    func gradient(_ cs: [CGColor], _ at: [CGFloat], _ y0: CGFloat, _ y1: CGFloat) {
        let g = CGGradient(colorsSpace: space, colors: cs as CFArray, locations: at)!
        c.drawLinearGradient(g, start: CGPoint(x: 0, y: y0), end: CGPoint(x: 0, y: y1), options: [])
    }
    // 影
    c.saveGState()
    c.setShadow(offset: CGSize(width: 0, height: -4 * s), blur: (small ? 4 : 8) * s, color: color(0, 0.1, 0.25, 0.55))
    c.addPath(body); c.setFillColor(color(0.1, 0.45, 0.85)); c.fillPath()
    c.restoreGState()
    // 本体：下ほど明るい Aqua 風の水色
    c.saveGState()
    c.addPath(body); c.clip()
    gradient([color(0.03, 0.30, 0.74), color(0.11, 0.53, 0.92), color(0.50, 0.88, 1.0)], [0, 0.5, 1], 102, 20)
    // 上側のつや
    if !small {
        c.saveGState()
        c.addPath(CGPath(ellipseIn: CGRect(x: -12, y: 62, width: 152, height: 76), transform: nil)); c.clip()
        gradient([color(1, 1, 1, 0.78), color(1, 1, 1, 0.12)], [0, 1], 102, 62)
        c.restoreGState()
    }
    // ふち
    c.addPath(body); c.setLineWidth(small ? 5 : 3); c.setStrokeColor(color(0.0, 0.20, 0.55, 0.75)); c.strokePath()
    c.restoreGState()
    // 矢印
    c.saveGState()
    c.setShadow(offset: CGSize(width: 0, height: -1.5 * s), blur: 3 * s, color: color(0, 0.12, 0.4, 0.8))
    c.beginTransparencyLayer(auxiliaryInfo: nil)
    c.setFillColor(color(1, 1, 1)); c.setStrokeColor(color(1, 1, 1))
    c.setLineJoin(.round); c.setLineWidth(3)
    for p in [arrow(small ? 43 : 47, up: true, small), arrow(small ? 84 : 81, up: false, small)] {
        c.addPath(p); c.drawPath(using: .fillStroke)
    }
    c.endTransparencyLayer()
    c.restoreGState()
    return c
}

let out = CommandLine.arguments[1]
for n in [16, 32, 48, 64, 128, 256] {
    let c = draw(n)
    let rep = NSBitmapImageRep(cgImage: c.makeImage()!)
    try! rep.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: "\(out)/icon_\(n).png"))
    let p = c.data!.assumingMemoryBound(to: UInt8.self)
    var raw = [UInt8](repeating: 0, count: n * n * 4)
    for i in 0..<(n * n) {
        let a = Int(p[i * 4 + 3])
        if a > 0 { for k in 0..<3 { raw[i * 4 + k] = UInt8(min(255, (Int(p[i * 4 + k]) * 255 + a / 2) / a)) } }
        raw[i * 4 + 3] = UInt8(a)
    }
    try! Data(raw).write(to: URL(fileURLWithPath: "\(out)/icon_\(n).rgba"))
}
