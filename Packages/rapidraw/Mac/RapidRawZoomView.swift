import AppKit
import SwiftUI

struct RapidRawZoomView: NSViewRepresentable {
    let image: CGImage
    let size: CGSize
    let documentID: String

    func makeNSView(context: Context) -> Canvas {
        Canvas()
    }

    func updateNSView(_ canvas: Canvas, context: Context) {
        canvas.update(image: image, size: size, documentID: documentID)
    }

    final class Canvas: NSView {
        private var image: NSImage?
        private var imageSize: CGSize = .zero
        private var documentID: String?
        private var zoom: CGFloat = 1
        private var offset: CGPoint = .zero
        private var dragPoint: CGPoint?

        override var isFlipped: Bool { true }
        override var isOpaque: Bool { false }

        func update(image: CGImage, size: CGSize, documentID: String) {
            if documentID != self.documentID || imageSize != size {
                self.documentID = documentID
                imageSize = size
                zoom = 1
                offset = .zero
            }
            self.image = NSImage(cgImage: image, size: size)
            needsDisplay = true
        }

        override func draw(_ dirtyRect: NSRect) {
            image?.draw(in: imageRect(), from: .zero, operation: .sourceOver, fraction: 1,
                        respectFlipped: true, hints: nil)
        }

        override func scrollWheel(with event: NSEvent) {
            let delta = event.scrollingDeltaY
            guard delta != 0, event.momentumPhase.isEmpty else { return }
            let sensitivity: CGFloat = event.hasPreciseScrollingDeltas ? 0.012 : 0.12
            updateZoom(by: exp(delta * sensitivity), around: convert(event.locationInWindow, from: nil))
        }

        override func magnify(with event: NSEvent) {
            updateZoom(by: 1 + event.magnification, around: convert(event.locationInWindow, from: nil))
        }

        override func mouseDown(with event: NSEvent) {
            let point = convert(event.locationInWindow, from: nil)
            if event.clickCount == 2 {
                toggleZoom(around: point)
                return
            }
            guard zoom > 1 else { return }
            dragPoint = point
        }

        private func toggleZoom(around point: CGPoint) {
            updateZoom(by: zoom > 1 ? 1 / zoom : 2, around: point)
        }

        override func mouseDragged(with event: NSEvent) {
            guard let dragPoint else { return }
            let point = convert(event.locationInWindow, from: nil)
            pan(by: CGPoint(x: point.x - dragPoint.x, y: point.y - dragPoint.y))
            self.dragPoint = point
        }

        private func pan(by translation: CGPoint) {
            offset.x += translation.x
            offset.y += translation.y
            clampOffset()
            needsDisplay = true
        }

        override func mouseUp(with event: NSEvent) {
            dragPoint = nil
        }

        override func setFrameSize(_ newSize: NSSize) {
            super.setFrameSize(newSize)
            clampOffset()
            needsDisplay = true
        }

        private func updateZoom(by factor: CGFloat, around point: CGPoint) {
            guard factor > 0 else { return }
            let next = min(max(zoom * factor, 1), 12)
            guard next != zoom else { return }
            let ratio = next / zoom
            let anchor = CGPoint(x: point.x - bounds.midX, y: point.y - bounds.midY)
            offset = CGPoint(x: anchor.x - (anchor.x - offset.x) * ratio,
                             y: anchor.y - (anchor.y - offset.y) * ratio)
            zoom = next
            clampOffset()
            needsDisplay = true
        }

        private func clampOffset() {
            let size = imageRect().size
            let limitX = max(0, (size.width - bounds.width) / 2)
            let limitY = max(0, (size.height - bounds.height) / 2)
            offset = CGPoint(x: min(max(offset.x, -limitX), limitX),
                             y: min(max(offset.y, -limitY), limitY))
        }

        private func imageRect() -> CGRect {
            guard imageSize.width > 0, imageSize.height > 0 else { return .zero }
            let fit = min(bounds.width / imageSize.width, bounds.height / imageSize.height)
            let size = CGSize(width: imageSize.width * fit * zoom, height: imageSize.height * fit * zoom)
            return CGRect(x: bounds.midX + offset.x - size.width / 2,
                          y: bounds.midY + offset.y - size.height / 2, width: size.width, height: size.height)
        }
    }
}
