import Foundation

enum RapidRawCurveChannel: String, CaseIterable, Identifiable {
    case luma, red, green, blue
    var id: Self { self }
}

struct RapidRawCurvePoint: Equatable {
    static let maximum = 255.0
    static let identity = [Self(x: 0, y: 0), Self(x: maximum, y: maximum)]
    let x: Double
    let y: Double

    static func read(_ channel: RapidRawCurveChannel, from adjustments: [String: Any]) -> [Self] {
        let curves = adjustments["curves"] as? [String: Any]
        guard let values = curves?[channel.rawValue] as? [[String: Double]] else { return identity }
        let points = values.compactMap { coordinates -> Self? in
            guard let x = coordinates["x"], let y = coordinates["y"],
                  (0...maximum).contains(x), (0...maximum).contains(y) else { return nil }
            return Self(x: x, y: y)
        }.sorted { $0.x < $1.x }
        return points.count >= 2 ? points : identity
    }

    static func write(_ points: [Self], for channel: RapidRawCurveChannel,
                      into adjustments: inout [String: Any]) {
        var curves = adjustments["curves"] as? [String: Any] ?? [:]
        let values = points.map { ["x": $0.x, "y": $0.y] }
        curves[channel.rawValue] = values
        adjustments["curves"] = curves
        // Keep the displayed point editor consistent when it reopens the sidecar.
        adjustments["curveMode"] = "point"
        adjustments["pointCurves"] = curves
    }
}
