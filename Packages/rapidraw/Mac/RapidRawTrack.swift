import AppKit
import SwiftUI

/// Native slider input with the same track and thumb as Lucia's other media workspaces.
struct RapidRawTrack: NSViewRepresentable {
    let title: String
    let value: Double
    let range: ClosedRange<Double>
    let onValue: (Double, Bool) -> Void
    let onCommit: () -> Void
    @Environment(\.isEnabled) private var enabled

    func makeNSView(context: Context) -> Slider {
        let slider = Slider()
        slider.cell = Cell()
        slider.isContinuous = true
        slider.target = slider
        slider.action = #selector(Slider.valueChanged)
        slider.setAccessibilityLabel(title)
        return slider
    }

    func updateNSView(_ slider: Slider, context: Context) {
        slider.minValue = range.lowerBound
        slider.maxValue = range.upperBound
        if !slider.tracking { slider.doubleValue = value }
        slider.isEnabled = enabled
        slider.onValue = onValue
        slider.onCommit = onCommit
    }

    final class Slider: NSSlider {
        private struct Drag {
            let minimumX: CGFloat
            let maximumX: CGFloat
            let grabOffset: CGFloat
        }

        private var drag: Drag?
        var tracking: Bool { drag != nil }
        var onValue: ((Double, Bool) -> Void)?
        var onCommit: (() -> Void)?

        override func mouseDown(with event: NSEvent) {
            guard isEnabled, let sliderCell = cell as? NSSliderCell else { return }
            window?.makeFirstResponder(self)
            let point = convert(event.locationInWindow, from: nil)
            let knob = sliderCell.knobRect(flipped: isFlipped)
            let before = doubleValue
            doubleValue = minValue
            let minimumX = sliderCell.knobRect(flipped: isFlipped).midX
            doubleValue = maxValue
            let maximumX = sliderCell.knobRect(flipped: isFlipped).midX
            doubleValue = before
            guard maximumX > minimumX else { return }
            drag = Drag(minimumX: minimumX, maximumX: maximumX,
                        grabOffset: knob.contains(point) ? point.x - knob.midX : 0)
            updateDrag(event)
        }

        override func mouseDragged(with event: NSEvent) {
            updateDrag(event)
        }

        override func mouseUp(with event: NSEvent) {
            guard drag != nil else { return }
            updateDrag(event)
            drag = nil
            onCommit?()
        }

        private func updateDrag(_ event: NSEvent) {
            guard let drag else { return }
            let x = convert(event.locationInWindow, from: nil).x - drag.grabOffset
            let fraction = min(max((x - drag.minimumX) / (drag.maximumX - drag.minimumX), 0), 1)
            doubleValue = minValue + Double(fraction) * (maxValue - minValue)
            valueChanged()
        }

        @objc func valueChanged() { onValue?(doubleValue, tracking) }
    }

    private final class Cell: NSSliderCell {
        override var knobThickness: CGFloat { LuciaMediaControls.sliderThumbSize }

        override func drawBar(inside rect: NSRect, flipped: Bool) {
            let knob = knobRect(flipped: flipped)
            let bar = NSRect(x: rect.minX, y: knob.midY - 1.5, width: rect.width, height: 3)
            let track = NSBezierPath(roundedRect: bar, xRadius: 1.5, yRadius: 1.5)
            NSColor(LuciaMediaControls.sliderTrack).setFill()
            track.fill()
            guard isEnabled else { return }
            NSGraphicsContext.saveGraphicsState()
            track.addClip()
            let filled = NSRect(x: bar.minX, y: bar.minY,
                                width: max(0, min(knob.midX - bar.minX, bar.width)), height: bar.height)
            NSColor(LuciaMediaControls.sliderFill).setFill()
            NSBezierPath(rect: filled).fill()
            NSGraphicsContext.restoreGraphicsState()
        }

        override func drawKnob(_ rect: NSRect) {
            let size = LuciaMediaControls.sliderThumbSize
            let knob = NSRect(x: rect.midX - size / 2, y: rect.midY - size / 2, width: size, height: size)
            let shape = NSBezierPath(ovalIn: knob)
            NSColor.white.withAlphaComponent(isEnabled ? 1 : 0.55).setFill()
            shape.fill()
            if isEnabled {
                NSColor(LuciaMediaControls.accent).setStroke()
                shape.lineWidth = 1
                shape.stroke()
            }
        }
    }
}
