import Darwin
import Foundation
import ImageIO

struct RapidRawPreview {
    let image: CGImage
    let width: Int
    let height: Int
}

enum RapidRawRenderer {
    static var executable: String? { installation?.executable }
    static var application: URL? { installation?.application }

    private static var installation: (application: URL, executable: String)? {
        let files = FileManager.default
        let configured = ProcessInfo.processInfo.environment["LUCIA_RAPIDRAW_APP"]
        let applications = configured.map { [URL(fileURLWithPath: $0)] } ?? [
            URL(fileURLWithPath: "/Applications/RapidRAW.app"),
            files.homeDirectoryForCurrentUser.appendingPathComponent("Applications/RapidRAW.app"),
        ]
        for application in applications {
            // Tauri requires the physical executable path. Foundation may shorten /private/tmp to /tmp.
            guard let url = Bundle(url: application)?.executableURL,
                  let path = realpath(url.path, nil) else { continue }
            defer { free(path) }
            let executable = String(cString: path)
            if files.isExecutableFile(atPath: executable) { return (application, executable) }
        }
        return nil
    }

    static func preview(source: URL, adjustments: Data, executable: String) throws -> RapidRawPreview {
        try render(source: source, adjustments: adjustments, executable: executable) { output in
            guard let image = CGImageSourceCreateWithURL(output as CFURL, nil),
                  let properties = CGImageSourceCopyPropertiesAtIndex(image, 0, nil) as? [CFString: Any],
                  let width = properties[kCGImagePropertyPixelWidth] as? Int,
                  let height = properties[kCGImagePropertyPixelHeight] as? Int,
                  let thumbnail = CGImageSourceCreateThumbnailAtIndex(image, 0, [
                    kCGImageSourceCreateThumbnailFromImageAlways: true,
                    kCGImageSourceCreateThumbnailWithTransform: true,
                    kCGImageSourceThumbnailMaxPixelSize: 2048,
                  ] as CFDictionary) else {
                throw RapidRawError.message("RapidRAW returned an unreadable preview.")
            }
            return RapidRawPreview(image: thumbnail, width: width, height: height)
        }
    }

    static func exportJPEG(source: URL, adjustments: Data, executable: String, destination: URL) throws {
        try render(source: source, adjustments: adjustments, executable: executable) { output in
            try Data(contentsOf: output, options: .mappedIfSafe).write(to: destination, options: .atomic)
        }
    }

    private static func render<Output>(source: URL, adjustments: Data, executable: String,
                                       consume: (URL) throws -> Output) throws -> Output {
        let files = FileManager.default
        let scratch = files.temporaryDirectory.appendingPathComponent("lucia-rapidraw-" + UUID().uuidString)
        try files.createDirectory(at: scratch, withIntermediateDirectories: false, attributes: [.posixPermissions: 0o700])
        defer { try? files.removeItem(at: scratch) }
        let input = scratch.appendingPathComponent(source.lastPathComponent)
        let output = scratch.appendingPathComponent("rendered.jpg")
        let preset = scratch.appendingPathComponent("adjustments.json")
        let diagnostics = scratch.appendingPathComponent("renderer.log")
        // Keep RapidRAW's export and metadata updates away from the original photo.
        try files.copyItem(at: source, to: input)
        try adjustments.write(to: preset)
        try Data().write(to: diagnostics)
        let log = try FileHandle(forWritingTo: diagnostics)
        defer { try? log.close() }
        let process = Process()
        // Process rewrites executable URLs. The exec utility preserves the physical path as an argument.
        process.executableURL = URL(fileURLWithPath: "/usr/bin/env")
        process.arguments = [executable, "export", input.path, "--output", output.path, "--format", "jpeg",
                             "--adjustments", preset.path]
        process.currentDirectoryURL = scratch
        process.standardOutput = log
        process.standardError = log
        try process.run()
        let deadline = ProcessInfo.processInfo.systemUptime + 120
        while process.isRunning && ProcessInfo.processInfo.systemUptime < deadline {
            Thread.sleep(forTimeInterval: 0.05)
        }
        if process.isRunning {
            process.terminate()
            Thread.sleep(forTimeInterval: 0.25)
            if process.isRunning { kill(process.processIdentifier, SIGKILL) }
            process.waitUntilExit()
            throw RapidRawError.message("RapidRAW did not finish rendering the photo.")
        }
        guard process.terminationStatus == 0, files.fileExists(atPath: output.path) else {
            if let reader = try? FileHandle(forReadingFrom: diagnostics) {
                defer { try? reader.close() }
                let detail = (try? reader.read(upToCount: 4096)) ?? Data()
                NSLog("RapidRAW renderer exited with status %d: %@", process.terminationStatus,
                      String(decoding: detail, as: UTF8.self))
            }
            throw RapidRawError.message("RapidRAW could not render this photo.")
        }
        return try consume(output)
    }
}
