import CoreGraphics
import CoreImage
import Foundation

/// QR codes for pairing offers, drawn by Core Image and returned as SVG so
/// that any client (this app's settings window, ANet One) shows them sharp
/// at any size.
public enum QRCode {
    /// The modules of the QR code of `text` (true: dark), row by row from
    /// the top, without a quiet zone. Error correction level M.
    public static func modules(_ text: String) -> [[Bool]]? {
        guard let filter = CIFilter(name: "CIQRCodeGenerator") else { return nil }
        filter.setValue(Data(text.utf8), forKey: "inputMessage")
        filter.setValue("M", forKey: "inputCorrectionLevel")
        guard let image = filter.outputImage else { return nil }
        let extent = image.extent.integral
        let w = Int(extent.width), h = Int(extent.height)
        guard w > 0, h > 0, w < 400, h < 400 else { return nil }
        // One pixel per module; read through a grey bitmap context, whose
        // first row in memory is the top of the image.
        let context = CIContext(options: [.useSoftwareRenderer: true])
        guard let cg = context.createCGImage(image, from: extent) else { return nil }
        var pixels = [UInt8](repeating: 255, count: w * h)
        let drawn = pixels.withUnsafeMutableBytes { raw -> Bool in
            guard let ctx = CGContext(data: raw.baseAddress, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w,
                                      space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGImageAlphaInfo.none.rawValue) else { return false }
            ctx.interpolationQuality = .none
            ctx.draw(cg, in: CGRect(x: 0, y: 0, width: w, height: h))
            return true
        }
        guard drawn else { return nil }
        var grid = (0..<h).map { y in (0..<w).map { x in pixels[y * w + x] < 128 } }
        // Trim the margin Core Image adds.
        guard let top = grid.firstIndex(where: { $0.contains(true) }),
              let bottom = grid.lastIndex(where: { $0.contains(true) }) else { return nil }
        let left = grid.compactMap { $0.firstIndex(of: true) }.min() ?? 0
        let right = grid.compactMap { $0.lastIndex(of: true) }.max() ?? 0
        grid = grid[top...bottom].map { Array($0[left...right]) }
        guard grid.count == grid.first?.count, grid.count >= 21 else { return nil }
        // Finder patterns sit top left, top right and bottom left; a grid read
        // upside down has its free corner at the top right.
        if !finder(grid, row: 0, col: grid.count - 7) && finder(grid, row: grid.count - 7, col: grid.count - 7) {
            grid.reverse()
        }
        return grid
    }

    /// Whether a 7 × 7 finder pattern starts at (row, col).
    static func finder(_ g: [[Bool]], row: Int, col: Int) -> Bool {
        guard row >= 0, col >= 0, row + 7 <= g.count, col + 7 <= g.count else { return false }
        for r in 0..<7 {
            for c in 0..<7 {
                let ring = r == 0 || r == 6 || c == 0 || c == 6
                let core = (2...4).contains(r) && (2...4).contains(c)
                if g[row + r][col + c] != (ring || core) { return false }
            }
        }
        return true
    }

    /// The QR code of `text` as an SVG document: black modules on white,
    /// one unit per module, with a quiet zone of four modules.
    public static func svg(_ text: String) -> String? {
        guard let grid = modules(text) else { return nil }
        return svg(modules: grid)
    }

    public static func svg(modules grid: [[Bool]]) -> String {
        let n = grid.count + 8
        var path = ""
        for (y, row) in grid.enumerated() {
            var x = 0
            while x < row.count {
                guard row[x] else { x += 1; continue }
                var run = 1
                while x + run < row.count && row[x + run] { run += 1 }
                path += "M\(x + 4) \(y + 4)h\(run)v1h-\(run)z"
                x += run
            }
        }
        return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 \(n) \(n)\" shape-rendering=\"crispEdges\">"
            + "<rect width=\"\(n)\" height=\"\(n)\" fill=\"#fff\"/><path fill=\"#000\" d=\"\(path)\"/></svg>"
    }
}
