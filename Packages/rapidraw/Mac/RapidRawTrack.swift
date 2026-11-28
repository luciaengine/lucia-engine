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
        private(set) var tracking = false
        var onValue: ((Double, Bool) -> Void)?
        var onCommit: (() -> Void)?

        override func mouseDown(with event: NSEvent) {
            tracking = true
            super.mouseDown(with: event)
            tracking = false
            onValue?(doubleValue, true)
            onCommit?()
        }

        @objc func valueChanged() { onValue?(doubleValue, tracking) }
    }

    private final class Cell: NSSliderCell {
        override var knobThickness: CGFloat { LuciaMediaControls.sliderThumbSize }

        override func drawBar(inside rect: NSRect, flipped: Bool) {
            let bar = NSRect(x: rect.minX, y: rect.midY - 1.5, width: rect.width, height: 3)
            let track = NSBezierPath(roundedRect: bar, xRadius: 1.5, yRadius: 1.5)
            NSColor(LuciaMediaControls.sliderTrack).setFill()
            track.fill()
            guard isEnabled else { return }
            NSGraphicsContext.saveGraphicsState()
            track.addClip()
            let center = knobRect(flipped: flipped).midX
            let filled = NSRect(x: bar.minX, y: bar.minY,
                                width: max(0, min(center - bar.minX, bar.width)), height: bar.height)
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
