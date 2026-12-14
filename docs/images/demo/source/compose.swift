// compose <frames.rgb> <track.tsv> <icon.png> <out.mp4> <out.gif> <stills dir>
import Foundation; import CoreGraphics; import CoreText; import ImageIO; import AVFoundation; import AppKit
let a = CommandLine.arguments, W = 160, H = 144, S = 1080, FPS = 50
let raw = try! Data(contentsOf: URL(fileURLWithPath: a[1]), options: .mappedIfSafe)
let space = CGColorSpace(name: CGColorSpace.sRGB)!
func rgb(_ c: Int, _ al: CGFloat = 1) -> CGColor { CGColor(colorSpace: space, components: [CGFloat(c >> 16 & 255)/255, CGFloat(c >> 8 & 255)/255, CGFloat(c & 255)/255, al])! }
var caps: [(Int, String, String)] = [], btns: [(Int, Int, String)] = [], end = 0
for l in try! String(contentsOfFile: a[2], encoding: .utf8).split(separator: "\n") {
  let f = l.components(separatedBy: "\t")
  if f[0] == "C" { caps.append((Int(f[1])!, f[2], f[3])) } else if f[0] == "B" { btns.append((Int(f[1])!, Int(f[2])!, f[3])) } else { end = Int(f[1])! }
}
let icon = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithURL(URL(fileURLWithPath: a[3]) as CFURL, nil)!, 0, nil)!
func font(_ size: CGFloat, _ w: NSFont.Weight) -> NSFont { let f = NSFont.systemFont(ofSize: size, weight: w); return NSFont(descriptor: f.fontDescriptor.withDesign(.rounded) ?? f.fontDescriptor, size: size) ?? f }
func text(_ g: CGContext, _ s: String, _ size: CGFloat, _ w: NSFont.Weight, _ c: CGColor, y: CGFloat, cx: CGFloat = 540) {
  let line = CTLineCreateWithAttributedString(NSAttributedString(string: s, attributes: [.font: font(size, w), .foregroundColor: NSColor(cgColor: c)!]))
  let width = CTLineGetTypographicBounds(line, nil, nil, nil)
  precondition(width < 1040, "too wide: \(s)")
  g.textPosition = CGPoint(x: cx - CGFloat(width)/2, y: CGFloat(S) - y); CTLineDraw(line, g)   // y: baseline from the top
}
func rect(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat) -> CGRect { CGRect(x: x, y: CGFloat(S) - y - h, width: w, height: h) }
let order = ["Left", "Up", "Down", "Right", "B", "A", "Select", "Start", "Menu"], label = ["Left": "\u{25C0}", "Up": "\u{25B2}", "Down": "\u{25BC}", "Right": "\u{25B6}"]
func screen(_ i: Int) -> CGImage {
  let p = CGDataProvider(data: raw.subdata(in: i*W*H*3..<(i+1)*W*H*3) as CFData)!
  return CGImage(width: W, height: H, bitsPerComponent: 8, bitsPerPixel: 24, bytesPerRow: W*3, space: space, bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.none.rawValue), provider: p, decode: nil, shouldInterpolate: false, intent: .defaultIntent)!
}
func draw(_ g: CGContext, _ i: Int) {
  g.setFillColor(rgb(0x0B2027)); g.fill(CGRect(x: 0, y: 0, width: S, height: S))
  if i >= end {
    g.interpolationQuality = .high; g.draw(icon, in: rect(420, 190, 240, 240))
    text(g, "Project Halcyon", 84, .bold, rgb(0xFFFFFF), y: 540)
    text(g, "Free and open source, for the ModRetro Chromatic", 36, .medium, rgb(0x7FD3DD), y: 604)
    g.setFillColor(rgb(0xFFA34D)); g.addPath(CGPath(roundedRect: rect(110, 672, 860, 84), cornerWidth: 20, cornerHeight: 20, transform: nil)); g.fillPath()
    text(g, "github.com/callmemitch27/Project-Halcyon", 38, .bold, rgb(0x0B2027), y: 727)
    text(g, "Menus drawn by the 1.0.0 firmware's own code on a computer.", 26, .regular, rgb(0x9DB4BA), y: 890)
    text(g, "Games and covers are made up, and loading is shortened. No games included.", 26, .regular, rgb(0x9DB4BA), y: 926)
    text(g, "An independent project, not affiliated with or endorsed by ModRetro.", 26, .regular, rgb(0x9DB4BA), y: 962)
    return
  }
  let c = caps.last { $0.0 <= i }!
  text(g, c.1, 60, .bold, rgb(0xFFFFFF), y: 76); text(g, c.2, 31, .medium, rgb(0x7FD3DD), y: 124)
  g.setFillColor(rgb(0x000000)); g.fill(rect(54, 146, 972, 876))
  g.interpolationQuality = .none; g.draw(screen(i), in: rect(60, 152, 960, 864))
  var x: CGFloat = 146
  for n in order {
    let w: CGFloat = n.count > 4 && label[n] == nil ? 118 : n == "Menu" ? 108 : 64
    let on = btns.contains { $0.2 == n && i >= $0.0 && i < $0.0 + max($0.1, 5) + 6 }
    g.setFillColor(on ? rgb(0xFFA34D) : rgb(0x16333C)); g.addPath(CGPath(roundedRect: rect(x, 1030, w, 40), cornerWidth: 12, cornerHeight: 12, transform: nil)); g.fillPath()
    text(g, label[n] ?? n, label[n] == nil ? 25 : 20, .bold, on ? rgb(0x0B2027) : rgb(0x6F8E96), y: label[n] == nil ? 1059 : 1057, cx: x + w/2)
    x += w + 12
  }
}
let total = end + FPS * 4
func context(_ p: UnsafeMutableRawPointer?, _ row: Int) -> CGContext { CGContext(data: p, width: S, height: S, bitsPerComponent: 8, bytesPerRow: row, space: space, bitmapInfo: CGImageAlphaInfo.premultipliedFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue)! }

// ---- MP4 ----
let mp4 = URL(fileURLWithPath: a[4]); try? FileManager.default.removeItem(at: mp4)
let writer = try! AVAssetWriter(outputURL: mp4, fileType: .mp4); writer.shouldOptimizeForNetworkUse = true
let input = AVAssetWriterInput(mediaType: .video, outputSettings: [AVVideoCodecKey: AVVideoCodecType.h264, AVVideoWidthKey: S, AVVideoHeightKey: S,
  AVVideoColorPropertiesKey: [AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2, AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2, AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2],
  AVVideoCompressionPropertiesKey: [AVVideoAverageBitRateKey: 6_000_000, AVVideoProfileLevelKey: AVVideoProfileLevelH264HighAutoLevel]])
let ad = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: input, sourcePixelBufferAttributes: [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA, kCVPixelBufferWidthKey as String: S, kCVPixelBufferHeightKey as String: S])
writer.add(input); precondition(writer.startWriting()); writer.startSession(atSourceTime: .zero)
for i in 0..<total {
  autoreleasepool {
    while !input.isReadyForMoreMediaData { usleep(1000) }
    var b: CVPixelBuffer?; CVPixelBufferPoolCreatePixelBuffer(nil, ad.pixelBufferPool!, &b)
    CVPixelBufferLockBaseAddress(b!, []); draw(context(CVPixelBufferGetBaseAddress(b!), CVPixelBufferGetBytesPerRow(b!)), i); CVPixelBufferUnlockBaseAddress(b!, [])
    CVBufferSetAttachment(b!, kCVImageBufferCGColorSpaceKey, space, .shouldPropagate)
    precondition(ad.append(b!, withPresentationTime: CMTime(value: CMTimeValue(i), timescale: CMTimeScale(FPS))))
  }
}
input.markAsFinished(); let sem = DispatchSemaphore(value: 0); writer.finishWriting { sem.signal() }; sem.wait()
precondition(writer.status == .completed, "\(String(describing: writer.error))")

// ---- GIF: half size, changed area only, its own colours per frame ----
let G = 540, step = 3
var gif = [UInt8]("GIF89a".utf8)
func u16(_ v: Int) { gif.append(UInt8(v & 255)); gif.append(UInt8(v >> 8 & 255)) }
u16(G); u16(G); gif += [0x70, 0, 0]; gif += [0x21, 0xFF, 11]; gif += [UInt8]("NETSCAPE2.0".utf8); gif += [3, 1, 0, 0, 0]
func lzw(_ px: [UInt8], _ bits: Int) {
  gif.append(UInt8(bits)); var block = [UInt8](), acc = 0, n = 0
  func put(_ c: Int, _ w: Int) { acc |= c << n; n += w; while n >= 8 { block.append(UInt8(acc & 255)); acc >>= 8; n -= 8; if block.count == 255 { gif.append(255); gif += block; block.removeAll(keepingCapacity: true) } } }
  let clear = 1 << bits; var table = [Int32](repeating: -1, count: 4096*256), next = clear + 2, width = bits + 1
  put(clear, width); var cur = Int(px[0])
  for v in px.dropFirst() {
    let k = cur * 256 + Int(v)
    if table[k] >= 0 { cur = Int(table[k]); continue }
    put(cur, width)
    if next < 4096 { table[k] = Int32(next); if next == 1 << width { width += 1 }; next += 1 }
    else { put(clear, width); for j in 0..<table.count { table[j] = -1 }; next = clear + 2; width = bits + 1 }
    cur = Int(v)
  }
  put(cur, width); put(clear + 1, width); if n > 0 { block.append(UInt8(acc & 255)) }
  if !block.isEmpty { gif.append(UInt8(block.count)); gif += block }; gif.append(0)
}
var big = [UInt32](repeating: 0, count: S*S), small = [UInt32](repeating: 0, count: G*G), shown = [UInt32](repeating: 0xFFFFFFFF, count: G*G), pending: Int? = nil, wait = 0
let gb = big.withUnsafeMutableBytes { context($0.baseAddress, S*4) }, gs = small.withUnsafeMutableBytes { CGContext(data: $0.baseAddress, width: G, height: G, bitsPerComponent: 8, bytesPerRow: G*4, space: space, bitmapInfo: CGImageAlphaInfo.premultipliedFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue)! }
func setDelay() { if let p = pending { gif[p] = UInt8(wait & 255); gif[p+1] = UInt8(wait >> 8) } }
for i in stride(from: 0, to: total, by: step) {
  autoreleasepool {
    draw(gb, i); gs.interpolationQuality = .medium; gs.draw(gb.makeImage()!, in: CGRect(x: 0, y: 0, width: G, height: G))
    if i < end { gs.interpolationQuality = .none; gs.draw(screen(i), in: CGRect(x: 30, y: G - 76 - 432, width: 480, height: 432)) }
    let d = gs.data!.assumingMemoryBound(to: UInt32.self)
    var x0 = G, y0 = G, x1 = -1, y1 = -1
    for y in 0..<G { for x in 0..<G { let v = d[y*G+x] & 0xFCFCFC; if v != shown[y*G+x] { x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = y } } }
    if x1 < 0 { wait += step * 2; return }
    setDelay(); wait = step * 2
    var count = [UInt32: Int](), px = [UInt32](); px.reserveCapacity((x1-x0+1)*(y1-y0+1))
    for y in y0...y1 { for x in x0...x1 { let v = d[y*G+x] & 0xFCFCFC; if v == shown[y*G+x] { px.append(0xFFFFFFFF) } else { px.append(v); count[v, default: 0] += 1; shown[y*G+x] = v } } }
    let pal = count.sorted { $0.value == $1.value ? $0.key < $1.key : $0.value > $1.value }.prefix(255).map(\.key)
    var map = [UInt32: UInt8](); for (n, c) in pal.enumerated() { map[c] = UInt8(n + 1) }
    for c in count.keys where map[c] == nil {
      var best = Int.max, at = 0
      for (n, p) in pal.enumerated() { let r = Int(c >> 16 & 255) - Int(p >> 16 & 255), g = Int(c >> 8 & 255) - Int(p >> 8 & 255), b = Int(c & 255) - Int(p & 255), e = r*r + g*g + b*b; if e < best { best = e; at = n } }
      map[c] = UInt8(at + 1)
    }
    var bits = 2; while 1 << bits < pal.count + 1 { bits += 1 }
    gif += [0x21, 0xF9, 4, 0x05]; pending = gif.count; gif += [0, 0, 0, 0]
    gif.append(0x2C); u16(x0); u16(y0); u16(x1-x0+1); u16(y1-y0+1); gif.append(UInt8(0x80 | (bits - 1)))
    for n in 0..<(1 << bits) { let c = n >= 1 && n <= pal.count ? pal[n-1] : 0; gif += [UInt8(c >> 16 & 255), UInt8(c >> 8 & 255), UInt8(c & 255)] }
    lzw(px.map { $0 == 0xFFFFFFFF ? 0 : map[$0]! }, bits)
  }
}
setDelay(); gif.append(0x3B); try! Data(gif).write(to: URL(fileURLWithPath: a[5]))
print("mp4 \((try! Data(contentsOf: mp4)).count / 1024) KB, gif \(gif.count / 1024) KB, \(Double(total) / Double(FPS)) s")
