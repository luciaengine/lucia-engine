import AppKit
import SwiftUI

final class RapidRawDropView<Content: View>: NSHostingView<Content> {
    var openPhoto: ((URL) -> Void)?

    required init(rootView: Content) {
        super.init(rootView: rootView)
        registerForDraggedTypes([.fileURL])
    }

    required init?(coder: NSCoder) { nil }

    static func photo(on pasteboard: NSPasteboard) -> URL? {
        let files = pasteboard.readObjects(forClasses: [NSURL.self], options: [.urlReadingFileURLsOnly: true])
        guard let files, files.count == 1, let url = files.first as? URL,
              RapidRawDocument.extensions.contains(url.pathExtension.lowercased()),
              (try? url.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true else { return nil }
        return url
    }

    override func draggingEntered(_ sender: any NSDraggingInfo) -> NSDragOperation {
        guard sender.draggingSourceOperationMask.contains(.copy),
              Self.photo(on: sender.draggingPasteboard) != nil else { return [] }
        return .copy
    }

    override func draggingUpdated(_ sender: any NSDraggingInfo) -> NSDragOperation {
        draggingEntered(sender)
    }

    override func prepareForDragOperation(_ sender: any NSDraggingInfo) -> Bool {
        draggingEntered(sender) == .copy && openPhoto != nil
    }

    override func performDragOperation(_ sender: any NSDraggingInfo) -> Bool {
        guard let url = Self.photo(on: sender.draggingPasteboard), let openPhoto else { return false }
        // The confirmation dialog runs after AppKit completes the drag.
        Task { @MainActor in openPhoto(url) }
        return true
    }
}
