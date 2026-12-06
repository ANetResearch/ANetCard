import Accelerate
import Foundation

/// Trains the intent model: softmax regression on the teacher's
/// probabilities (knowledge distillation), Adam with weight decay, and an
/// evaluation on held-out samples.
public enum IntentTrainer {
    public struct Sample {
        public var text: String
        public var x: [Float]
        public var target: [Float]   // the teacher's probabilities, in label order
        public init(text: String, x: [Float], target: [Float]) {
            self.text = text
            self.x = x
            self.target = target
        }
    }

    public struct Result {
        public var weights: [[Float]]
        public var bias: [Float]
        public var trainAccuracy: Double
        public var testAccuracy: Double
        public var agreement: [String: Double]   // per label, held-out
        public var confusions: [String]
    }

    public static func train(_ samples: [Sample], labels: [String], epochs: Int = 600, rate: Float = 0.02,
                             decay: Float = 1e-4, holdout: Double = 0.2, seed: UInt64 = 7) -> Result {
        let k = labels.count
        let d = samples.first?.x.count ?? 0
        // Deterministic split, stratified by the teacher's top label.
        var rng = SplitMix(seed: seed)
        var train: [Sample] = []
        var test: [Sample] = []
        let byLabel = Dictionary(grouping: samples) { argmax($0.target) }
        for (_, group) in byLabel.sorted(by: { $0.key < $1.key }) {
            var g = group
            g.shuffle(using: &rng)
            let n = Int((Double(g.count) * holdout).rounded())
            test += g.prefix(n)
            train += g.dropFirst(n)
        }
        var w = [[Float]](repeating: [Float](repeating: 0, count: d), count: k)
        var b = [Float](repeating: 0, count: k)
        var mw = w, vw = w
        var mb = b, vb = b
        let beta1: Float = 0.9, beta2: Float = 0.999, eps: Float = 1e-8
        let n = Float(max(train.count, 1))
        for epoch in 1...epochs {
            var gw = [[Float]](repeating: [Float](repeating: 0, count: d), count: k)
            var gb = [Float](repeating: 0, count: k)
            for s in train {
                let p = forward(w, b, s.x)
                for j in 0..<k {
                    var delta = (p[j] - s.target[j]) / n
                    gb[j] += delta
                    s.x.withUnsafeBufferPointer { xp in
                        gw[j].withUnsafeMutableBufferPointer { gp in
                            vDSP_vsma(xp.baseAddress!, 1, &delta, gp.baseAddress!, 1, gp.baseAddress!, 1, vDSP_Length(d))
                        }
                    }
                }
            }
            let c1 = 1 - pow(beta1, Float(epoch)), c2 = 1 - pow(beta2, Float(epoch))
            for j in 0..<k {
                for i in 0..<d {
                    let g = gw[j][i] + decay * w[j][i]
                    mw[j][i] = beta1 * mw[j][i] + (1 - beta1) * g
                    vw[j][i] = beta2 * vw[j][i] + (1 - beta2) * g * g
                    w[j][i] -= rate * (mw[j][i] / c1) / ((vw[j][i] / c2).squareRoot() + eps)
                }
                mb[j] = beta1 * mb[j] + (1 - beta1) * gb[j]
                vb[j] = beta2 * vb[j] + (1 - beta2) * gb[j] * gb[j]
                b[j] -= rate * (mb[j] / c1) / ((vb[j] / c2).squareRoot() + eps)
            }
        }
        func accuracy(_ set: [Sample]) -> Double {
            guard !set.isEmpty else { return 0 }
            return Double(set.filter { argmax(forward(w, b, $0.x)) == argmax($0.target) }.count) / Double(set.count)
        }
        var agreement: [String: Double] = [:]
        var confusions: [String] = []
        for (j, label) in labels.enumerated() {
            let mine = test.filter { argmax($0.target) == j }
            if !mine.isEmpty {
                agreement[label] = Double(mine.filter { argmax(forward(w, b, $0.x)) == j }.count) / Double(mine.count)
            }
        }
        for s in test {
            let got = argmax(forward(w, b, s.x))
            let want = argmax(s.target)
            if got != want { confusions.append("\(s.text) → \(labels[got])（教师：\(labels[want])）") }
        }
        return Result(weights: w, bias: b, trainAccuracy: accuracy(train), testAccuracy: accuracy(test),
                      agreement: agreement, confusions: confusions)
    }

    static func forward(_ w: [[Float]], _ b: [Float], _ x: [Float]) -> [Float] {
        var logits = b
        for j in 0..<w.count {
            var dot: Float = 0
            vDSP_dotpr(w[j], 1, x, 1, &dot, vDSP_Length(x.count))
            logits[j] += dot
        }
        return IntentModel.softmax(logits)
    }

    static func argmax(_ v: [Float]) -> Int { v.indices.max { v[$0] < v[$1] } ?? 0 }
}

/// A small deterministic random generator for reproducible splits.
public struct SplitMix: RandomNumberGenerator {
    var state: UInt64
    public init(seed: UInt64) { state = seed }
    public mutating func next() -> UInt64 {
        state &+= 0x9E37_79B9_7F4A_7C15
        var z = state
        z = (z ^ (z >> 30)) &* 0xBF58_476D_1CE4_E5B9
        z = (z ^ (z >> 27)) &* 0x94D0_49BB_1331_11EB
        return z ^ (z >> 31)
    }
}
