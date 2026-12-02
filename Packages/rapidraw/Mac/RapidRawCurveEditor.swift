import SwiftUI

struct RapidRawCurveEditor: View {
    let points: (RapidRawCurveChannel) -> [RapidRawCurvePoint]
    let preview: (RapidRawCurveChannel, [RapidRawCurvePoint]) -> Void
    let change: (RapidRawCurveChannel, [RapidRawCurvePoint]) -> Void
    @State private var channel: RapidRawCurveChannel = .luma
    @State private var selected: Int?
    @State private var draft: [RapidRawCurvePoint]?

    var body: some View {
        VStack(spacing: 8) {
            Picker("Curve Channel", selection: $channel) {
                ForEach(RapidRawCurveChannel.allCases) { item in
                    Text(item.rawValue.capitalized).tag(item)
                }
            }
            .labelsHidden()
            .pickerStyle(.segmented)
            .task(id: channel) { selected = nil }
            GeometryReader { geometry in
                Canvas { context, size in
                    draw(in: context, size: size)
                }
                .contentShape(Rectangle())
                .gesture(DragGesture(minimumDistance: 0)
                    .onChanged { update($0.location, in: geometry.size) }
                    .onEnded { _ in
                        if let draft { change(channel, draft) }
                        draft = nil
                    })
            }
            .aspectRatio(1, contentMode: .fit)
            .background(.black.opacity(0.25))
            .accessibilityLabel("Curve Points")
            HStack {
                Button("Delete Point", action: deletePoint)
                    .disabled(selected.map { $0 <= 0 || $0 >= points(channel).count - 1 } ?? true)
                Spacer()
                Button("Reset Curve") {
                    selected = nil
                    change(channel, RapidRawCurvePoint.identity)
                }
            }.buttonStyle(LuciaMediaButtonStyle())
        }
    }

    private func draw(in context: GraphicsContext, size: CGSize) {
        let values = draft ?? points(channel)
        let plot = values.map { screenPoint($0, size: size) }
        let grid = Path { path in
            for line in 1...3 {
                let fraction = CGFloat(line) / 4
                path.move(to: CGPoint(x: size.width * fraction, y: 0))
                path.addLine(to: CGPoint(x: size.width * fraction, y: size.height))
                path.move(to: CGPoint(x: 0, y: size.height * fraction))
                path.addLine(to: CGPoint(x: size.width, y: size.height * fraction))
            }
        }
        context.stroke(grid, with: .color(.secondary.opacity(0.4)), lineWidth: 1)
        let curve = Path { path in path.addLines(plot) }
        let color: Color = switch channel {
        case .luma: .white
        case .red: .red
        case .green: .green
        case .blue: .blue
        }
        context.stroke(curve, with: .color(color), lineWidth: 1.5)
        for (index, point) in plot.enumerated() {
            let radius = index == selected ? 5.0 : 3.5
            let dot = CGRect(x: point.x - radius, y: point.y - radius, width: radius * 2, height: radius * 2)
            context.fill(Path(ellipseIn: dot), with: .color(color))
        }
    }

    private func screenPoint(_ point: RapidRawCurvePoint, size: CGSize) -> CGPoint {
        let maximum = RapidRawCurvePoint.maximum
        return CGPoint(x: point.x / maximum * size.width, y: (1 - point.y / maximum) * size.height)
    }

    private func update(_ location: CGPoint, in size: CGSize) {
        guard size.width > 0, size.height > 0 else { return }
        let maximum = RapidRawCurvePoint.maximum
        let x = min(max(location.x / size.width * maximum, 0), maximum)
        let y = min(max((1 - location.y / size.height) * maximum, 0), maximum)
        var values = draft ?? points(channel)
        if draft == nil {
            if let nearby = values.firstIndex(where: { point in
                let screen = screenPoint(point, size: size)
                return hypot(location.x - screen.x, location.y - screen.y) <= 10
            }) {
                selected = nearby
            } else {
                guard let next = values.firstIndex(where: { $0.x > x }), next > 0 else { return }
                values.insert(RapidRawCurvePoint(x: x, y: y), at: next)
                selected = next
            }
        }
        guard let index = selected, values.indices.contains(index) else { return }
        var input = values[index].x
        if index > 0, index < values.count - 1 {
            let lower = values[index - 1].x
            let upper = values[index + 1].x
            let spacing = min(1, (upper - lower) / 3)
            input = min(max(x, lower + spacing), upper - spacing)
        }
        values[index] = RapidRawCurvePoint(x: input, y: y)
        draft = values
        preview(channel, values)
    }

    private func deletePoint() {
        var values = points(channel)
        guard let selected, selected > 0, selected < values.count - 1 else { return }
        values.remove(at: selected)
        self.selected = nil
        change(channel, values)
    }
}
