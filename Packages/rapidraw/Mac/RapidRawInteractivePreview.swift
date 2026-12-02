import CoreImage

enum RapidRawInteractivePreview {
    enum Edit: Sendable {
        case slider(RapidRawAdjustment, Double)
        case curve(RapidRawCurveChannel, before: [RapidRawCurvePoint], after: [RapidRawCurvePoint])
    }

    private static let colorSpace = CGColorSpace(name: CGColorSpace.sRGB)!
    private static let context = CIContext(options: [.workingColorSpace: colorSpace, .cacheIntermediates: false])

    static func render(base: CGImage, edit: Edit) -> CGImage? {
        let input = CIImage(cgImage: base)
        let scale = min(1, 960 / max(input.extent.width, input.extent.height))
        let image = input.transformed(by: CGAffineTransform(scaleX: scale, y: scale))
        let output: CIImage
        switch edit {
        case .slider(let field, let delta):
            output = apply(field, delta: delta, to: image)
        case .curve(let channel, let before, let after):
            output = applyCurve(channel, before: before, after: after, to: image)
        }
        return context.createCGImage(output, from: image.extent, format: .RGBA8, colorSpace: colorSpace)
    }

    private static func apply(_ field: RapidRawAdjustment, delta: Double, to image: CIImage) -> CIImage {
        let amount = delta / 100
        switch field {
        case .exposure:
            return image.applyingFilter("CIExposureAdjust", parameters: [kCIInputEVKey: delta])
        case .brightness:
            return image.applyingFilter("CIColorControls", parameters: [kCIInputBrightnessKey: delta / 12])
        case .contrast, .dehaze:
            return image.applyingFilter("CIColorControls", parameters: [kCIInputContrastKey: pow(2, amount)])
        case .saturation:
            return image.applyingFilter("CIColorControls", parameters: [kCIInputSaturationKey: max(0, 1 + amount)])
        case .vibrance:
            return image.applyingFilter("CIVibrance", parameters: [kCIInputAmountKey: amount])
        case .hue:
            return image.applyingFilter("CIHueAdjust", parameters: [kCIInputAngleKey: delta * .pi / 180])
        case .temperature, .tint:
            let temperature = field == .temperature ? 6500 - delta * 25 : 6500
            let tint = field == .tint ? delta : 0
            return image.applyingFilter("CITemperatureAndTint", parameters: [
                "inputNeutral": CIVector(x: temperature, y: tint),
                "inputTargetNeutral": CIVector(x: 6500, y: 0),
            ])
        case .shadows, .blacks:
            return image.applyingFilter("CIHighlightShadowAdjust", parameters: ["inputShadowAmount": amount])
        case .highlights, .whites:
            return image.applyingFilter("CIHighlightShadowAdjust", parameters: ["inputHighlightAmount": 1 + amount])
        case .sharpness, .clarity, .structure:
            if amount >= 0 {
                return image.applyingFilter("CIUnsharpMask", parameters: [
                    kCIInputIntensityKey: amount, kCIInputRadiusKey: field == .sharpness ? 2 : 8,
                ])
            }
            return image.applyingFilter("CIGaussianBlur", parameters: [kCIInputRadiusKey: -amount * 3])
        case .lumaNoiseReduction, .colorNoiseReduction:
            if amount >= 0 {
                return image.applyingFilter("CINoiseReduction", parameters: ["inputNoiseLevel": amount * 0.08])
            }
            return image.applyingFilter("CISharpenLuminance", parameters: [kCIInputSharpnessKey: -amount * 0.5])
        case .vignetteAmount:
            return image.applyingFilter("CIVignette", parameters: [kCIInputIntensityKey: -amount * 1.5])
        case .grainAmount:
            if amount < 0 {
                return image.applyingFilter("CINoiseReduction", parameters: ["inputNoiseLevel": -amount * 0.06])
            }
            guard let random = CIFilter(name: "CIRandomGenerator")?.outputImage else { return image }
            let noise = random
                .cropped(to: image.extent)
                .applyingFilter("CIColorControls", parameters: [kCIInputSaturationKey: 0])
            return image.applyingFilter("CIDissolveTransition", parameters: [
                kCIInputTargetImageKey: noise, kCIInputTimeKey: max(0, min(1, amount * 0.2)),
            ])
        }
    }

    private static func applyCurve(_ channel: RapidRawCurveChannel, before: [RapidRawCurvePoint],
                                   after: [RapidRawCurvePoint], to image: CIImage) -> CIImage {
        let dimension = 32
        let mapped = (0..<dimension).map { index -> Float in
            let maximum = RapidRawCurvePoint.maximum
            let input = Double(index) * maximum / Double(dimension - 1)
            let delta = sample(after, at: input) - sample(before, at: input)
            return Float(min(max((input + delta) / maximum, 0), 1))
        }
        let affectsRed = channel == .luma || channel == .red
        let affectsGreen = channel == .luma || channel == .green
        let affectsBlue = channel == .luma || channel == .blue
        var cube: [Float] = []
        cube.reserveCapacity(dimension * dimension * dimension * 4)
        for blue in 0..<dimension {
            for green in 0..<dimension {
                for red in 0..<dimension {
                    cube.append(affectsRed ? mapped[red] : Float(red) / Float(dimension - 1))
                    cube.append(affectsGreen ? mapped[green] : Float(green) / Float(dimension - 1))
                    cube.append(affectsBlue ? mapped[blue] : Float(blue) / Float(dimension - 1))
                    cube.append(1)
                }
            }
        }
        return image.applyingFilter("CIColorCube", parameters: [
            "inputCubeDimension": dimension, "inputCubeData": cube.withUnsafeBytes { Data($0) },
        ])
    }

    private static func sample(_ points: [RapidRawCurvePoint], at x: Double) -> Double {
        guard let first = points.first, let last = points.last else { return x }
        if x <= first.x { return first.y }
        for (lower, upper) in zip(points, points.dropFirst()) where x <= upper.x && upper.x > lower.x {
            let position = (x - lower.x) / (upper.x - lower.x)
            return lower.y + (upper.y - lower.y) * position
        }
        return last.y
    }
}
