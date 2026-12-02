import SwiftUI

struct RapidRawCropView: View {
    let preview: RapidRawPreview
    let apply: (CGRect) -> Void
    let cancel: () -> Void
    @State private var selection: CGRect?

    var body: some View {
        VStack(spacing: 8) {
            GeometryReader { geometry in
                let scale = min(geometry.size.width / Double(preview.width),
                                geometry.size.height / Double(preview.height))
                let size = CGSize(width: Double(preview.width) * scale, height: Double(preview.height) * scale)
                ZStack(alignment: .topLeading) {
                    Image(decorative: preview.image, scale: 1).resizable()
                    if let selection {
                        Rectangle().strokeBorder(.white, lineWidth: 2)
                            .frame(width: selection.width * size.width, height: selection.height * size.height)
                            .offset(x: selection.minX * size.width, y: selection.minY * size.height)
                    }
                }
                .frame(width: size.width, height: size.height)
                .contentShape(Rectangle())
                .gesture(DragGesture(minimumDistance: 1).onChanged {
                    select(from: $0.startLocation, to: $0.location, in: size)
                })
                .position(x: geometry.size.width / 2, y: geometry.size.height / 2)
            }
            HStack {
                Text("Drag a rectangle to crop the photo.").foregroundStyle(.secondary)
                Spacer()
                Button("Cancel", action: cancel)
                Button("Apply Crop") {
                    if let selection { apply(selection) }
                }
                .disabled(selection.map { $0.width * Double(preview.width) < 2 ||
                                           $0.height * Double(preview.height) < 2 } ?? true)
            }.buttonStyle(LuciaMediaButtonStyle())
        }.padding(16)
    }

    private func select(from start: CGPoint, to end: CGPoint, in size: CGSize) {
        guard size.width > 0, size.height > 0 else { return }
        let left = min(max(min(start.x, end.x), 0), size.width)
        let right = min(max(max(start.x, end.x), 0), size.width)
        let top = min(max(min(start.y, end.y), 0), size.height)
        let bottom = min(max(max(start.y, end.y), 0), size.height)
        selection = CGRect(x: left / size.width, y: top / size.height,
                           width: (right - left) / size.width, height: (bottom - top) / size.height)
    }
}
