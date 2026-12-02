import AppKit
import SwiftUI
import UniformTypeIdentifiers

@MainActor
private final class RapidRawWorkspace: ObservableObject {
    private let projectAssets: URL
    private let undoManager = UndoManager()
    private var revision = 0
    private var renderedRevision: Int?
    private var folderRequest: Task<Void, Never>?
    private var interactiveEpoch = 0
    private var interactiveBase: CGImage?
    private var pendingInteractive: (image: CGImage, edit: RapidRawInteractivePreview.Edit, epoch: Int)?
    private var renderingInteractive = false
    @Published private var draft: (field: RapidRawAdjustment, value: Double)?
    @Published private(set) var document: RapidRawDocument?
    @Published private(set) var preview: RapidRawPreview?
    @Published private(set) var interactivePreview: CGImage?
    @Published private(set) var status = ""
    @Published private(set) var rendering = false
    @Published private(set) var exporting = false
    @Published private(set) var exportStatus = ""
    @Published var cropping = false
    @Published private(set) var sourceFolder: URL?
    @Published private(set) var sourcePhotos: [URL] = []

    init(projectAssets: URL) {
        self.projectAssets = projectAssets.resolvingSymlinksInPath().standardizedFileURL
        undoManager.groupsByEvent = false
        if RapidRawRenderer.executable == nil { status = "Install RapidRAW 1.7.1 or later to render RAW previews." }
    }

    var canUndo: Bool { undoManager.canUndo }
    var canRedo: Bool { undoManager.canRedo }
    var dirty: Bool { document?.dirty == true }
    var hasCrop: Bool { document?.adjustments["crop"] is [String: Any] }
    var previewReady: Bool { preview != nil && renderedRevision == revision }
    var toneMapper: String { document?.adjustments["toneMapper"] as? String == "agx" ? "agx" : "basic" }

    func browse() {
        let panel = NSOpenPanel()
        panel.allowedContentTypes = RapidRawDocument.extensions.sorted().compactMap { UTType(filenameExtension: $0) }
        panel.canChooseDirectories = false
        guard panel.runModal() == .OK, let url = panel.url else { return }
        openFromPanel(url)
    }

    func openFromPanel(_ url: URL) {
        guard url.resolvingSymlinksInPath().standardizedFileURL != document?.source else { return }
        guard confirmClose() else { return }
        do { try open(url) } catch { status = error.localizedDescription }
    }

    func browseFolder() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = false
        panel.canChooseDirectories = true
        panel.directoryURL = sourceFolder ?? projectAssets
        guard panel.runModal() == .OK, let url = panel.url else { return }
        loadFolder(url)
    }

    private func loadFolder(_ url: URL) {
        let folder = url.resolvingSymlinksInPath().standardizedFileURL
        folderRequest?.cancel()
        sourceFolder = folder
        sourcePhotos = []
        folderRequest = Task { [weak self] in
            let result = await Task.detached(priority: .userInitiated) {
                Result { try RapidRawDocument.photos(in: folder) }
            }.value
            guard !Task.isCancelled, let self else { return }
            switch result {
            case .success(let photos): sourcePhotos = photos
            case .failure(let error):
                sourceFolder = nil
                status = error.localizedDescription
            }
        }
    }

    func openInRapidRaw() {
        guard !dirty else { return }
        guard let application = RapidRawRenderer.application else {
            status = "Install RapidRAW 1.7.1 or later to open the full editor."
            return
        }
        let files = document.map { [$0.source] } ?? []
        Task {
            do {
                let configuration = NSWorkspace.OpenConfiguration()
                if files.isEmpty {
                    _ = try await NSWorkspace.shared.openApplication(at: application, configuration: configuration)
                } else {
                    _ = try await NSWorkspace.shared.open(files, withApplicationAt: application, configuration: configuration)
                }
            } catch {
                status = error.localizedDescription
            }
        }
    }

    @discardableResult
    private func open(_ url: URL) throws -> RapidRawDocument {
        guard RapidRawRenderer.executable != nil else {
            throw RapidRawError.message("Install RapidRAW 1.7.1 or later to render RAW previews.")
        }
        let opened = try RapidRawDocument(source: url)
        draft = nil
        clearInteractivePreview()
        document = opened
        cropping = false
        let folder = opened.source.deletingLastPathComponent()
        if folder != sourceFolder { loadFolder(folder) }
        undoManager.removeAllActions()
        preview = nil
        refreshPreview()
        return opened
    }

    func value(_ field: RapidRawAdjustment) -> Double {
        if let draft, draft.field == field { return draft.value }
        return document?.adjustments[field.rawValue] as? Double ?? 0
    }

    func changeToneMapper(_ value: String) {
        guard let document, toneMapper != value else { return }
        var adjustments = document.adjustments
        adjustments["toneMapper"] = value
        replaceAdjustments(adjustments)
    }

    func rotateClockwise() {
        guard let document, !hasCrop else { return }
        var adjustments = document.adjustments
        let current = adjustments["orientationSteps"] as? Int ?? 0
        adjustments["orientationSteps"] = (current % 4 + 5) % 4
        replaceAdjustments(adjustments)
    }

    func flip(_ key: String) {
        guard let document, !hasCrop else { return }
        var adjustments = document.adjustments
        adjustments[key] = !(adjustments[key] as? Bool ?? false)
        replaceAdjustments(adjustments)
    }

    func applyCrop(_ selection: CGRect) {
        cropping = false
        guard let document, let preview, previewReady else { return }
        var adjustments = document.adjustments
        let current = adjustments["crop"] as? [String: Double]
        let left = floor(selection.minX * Double(preview.width))
        let top = floor(selection.minY * Double(preview.height))
        let right = ceil(selection.maxX * Double(preview.width))
        let bottom = ceil(selection.maxY * Double(preview.height))
        adjustments["crop"] = [
            "x": (current?["x"] ?? 0) + left,
            "y": (current?["y"] ?? 0) + top,
            "width": right - left,
            "height": bottom - top,
        ]
        replaceAdjustments(adjustments)
    }

    func resetCrop() {
        guard let document, hasCrop else { return }
        var adjustments = document.adjustments
        adjustments.removeValue(forKey: "crop")
        replaceAdjustments(adjustments)
    }

    func curve(_ channel: RapidRawCurveChannel) -> [RapidRawCurvePoint] {
        RapidRawCurvePoint.read(channel, from: document?.adjustments ?? [:])
    }

    func changeCurve(_ channel: RapidRawCurveChannel, points: [RapidRawCurvePoint]) {
        interactiveBase = nil
        if points == curve(channel) {
            clearInteractivePreview()
            return
        }
        guard let document else { return }
        var adjustments = document.adjustments
        RapidRawCurvePoint.write(points, for: channel, into: &adjustments)
        replaceAdjustments(adjustments)
    }

    func previewCurve(_ channel: RapidRawCurveChannel, points: [RapidRawCurvePoint]) {
        requestInteractivePreview(.curve(channel, before: curve(channel), after: points))
    }

    func change(_ field: RapidRawAdjustment, to value: Double) {
        guard let document, value != self.value(field) else { return }
        var values = document.adjustments
        values[field.rawValue] = value
        replaceAdjustments(values)
    }

    func previewChange(_ field: RapidRawAdjustment, to value: Double) {
        guard document != nil, value != self.value(field) else { return }
        draft = (field, value)
        let committed = document?.adjustments[field.rawValue] as? Double ?? 0
        requestInteractivePreview(.slider(field, value - committed))
    }

    func commitChange(_ field: RapidRawAdjustment) {
        guard let draft, draft.field == field, let document else { return }
        self.draft = nil
        interactiveBase = nil
        guard draft.value != value(field) else {
            clearInteractivePreview()
            return
        }
        var values = document.adjustments
        values[field.rawValue] = draft.value
        replaceAdjustments(values)
    }

    private func replaceAdjustments(_ values: [String: Any]) {
        guard var updated = document else { return }
        let before = updated.adjustments
        let beginGroup = !undoManager.isUndoing && !undoManager.isRedoing
        if beginGroup { undoManager.beginUndoGrouping() }
        undoManager.registerUndo(withTarget: self) { target in
            MainActor.assumeIsolated { target.replaceAdjustments(before) }
        }
        if beginGroup { undoManager.endUndoGrouping() }
        updated.adjustments = values
        document = updated
        refreshPreview()
    }

    private func requestInteractivePreview(_ edit: RapidRawInteractivePreview.Edit) {
        if interactiveBase == nil {
            interactiveBase = interactivePreview ?? preview?.image
            interactiveEpoch += 1
        }
        guard let interactiveBase else { return }
        pendingInteractive = (interactiveBase, edit, interactiveEpoch)
        if !renderingInteractive { renderInteractivePreview() }
    }

    private func renderInteractivePreview() {
        guard let request = pendingInteractive else { return }
        pendingInteractive = nil
        renderingInteractive = true
        Task { [weak self] in
            let image = await Task.detached(priority: .userInitiated) {
                RapidRawInteractivePreview.render(base: request.image, edit: request.edit)
            }.value
            guard let self else { return }
            if request.epoch == interactiveEpoch, let image { interactivePreview = image }
            renderingInteractive = false
            renderInteractivePreview()
        }
    }

    private func clearInteractivePreview() {
        interactiveEpoch += 1
        interactiveBase = nil
        pendingInteractive = nil
        interactivePreview = nil
    }

    func undo() { undoManager.undo() }
    func redo() { undoManager.redo() }
    func saveFromPanel() { do { try save() } catch { status = error.localizedDescription } }

    func exportJPEG() {
        guard let document, let executable = RapidRawRenderer.executable else { return }
        let panel = NSSavePanel()
        panel.allowedContentTypes = [.jpeg]
        panel.nameFieldStringValue = document.source.deletingPathExtension().lastPathComponent + ".jpg"
        guard panel.runModal() == .OK, let destination = panel.url else { return }
        do {
            let adjustments = try JSONSerialization.data(withJSONObject: document.adjustments)
            let source = document.source
            exporting = true
            exportStatus = "Exporting JPEG…"
            Task { [weak self] in
                let result = await Task.detached(priority: .userInitiated) {
                    Result {
                        try RapidRawRenderer.exportJPEG(source: source, adjustments: adjustments,
                                                       executable: executable, destination: destination)
                    }
                }.value
                guard let self else { return }
                exporting = false
                switch result {
                case .success: exportStatus = "Exported \(destination.lastPathComponent)."
                case .failure(let error): exportStatus = error.localizedDescription
                }
            }
        } catch {
            exportStatus = error.localizedDescription
        }
    }

    private func save() throws {
        guard var updated = document else { return }
        try updated.save()
        document = updated
        if !rendering { status = "Adjustments saved." }
    }

    func confirmClose() -> Bool {
        guard let document, document.dirty else { return true }
        let prompt = NSAlert()
        prompt.messageText = "Save changes to “\(document.source.lastPathComponent)”?"
        prompt.informativeText = "RapidRAW adjustments are saved alongside the photo."
        prompt.addButton(withTitle: "Save")
        prompt.addButton(withTitle: "Don’t Save")
        prompt.addButton(withTitle: "Cancel")
        switch LuciaMediaDialog.run(prompt) {
        case .alertFirstButtonReturn:
            do { try save(); return true } catch { status = error.localizedDescription; return false }
        case .alertSecondButtonReturn: return true
        default: return false
        }
    }

    private func refreshPreview() {
        revision += 1
        if !rendering { renderPreview() }
    }

    private func renderPreview() {
        guard let document, let executable = RapidRawRenderer.executable else { return }
        guard let adjustments = try? JSONSerialization.data(withJSONObject: document.adjustments) else { return }
        let source = document.source
        let requested = revision
        rendering = true
        status = ""
        Task { [weak self] in
            let result = await Task.detached(priority: .userInitiated) {
                Result { try RapidRawRenderer.preview(source: source, adjustments: adjustments, executable: executable) }
            }.value
            guard let self else { return }
            rendering = false
            let isLatest = requested == revision
            defer { if !isLatest { renderPreview() } }
            guard isLatest else { return }
            switch result {
            case .success(let image):
                preview = image
                renderedRevision = requested
                if interactiveBase == nil { clearInteractivePreview() }
                status = ""
            case .failure(let error):
                if interactiveBase == nil { clearInteractivePreview() }
                status = error.localizedDescription
            }
        }
    }

    func command(_ request: [String: Any]) -> [String: Any] {
        do {
            let operation = request["operation"] as? String
            if operation == "inspect" {
                guard let document else { return ["photoOpen": false, "status": status] }
                return ["photoOpen": true, "documentId": document.id, "name": document.source.lastPathComponent,
                        "adjustments": Dictionary(uniqueKeysWithValues: RapidRawAdjustment.allCases.map {
                            ($0.rawValue, value($0))
                        }), "dirty": document.dirty, "previewReady": previewReady, "status": status]
            }
            if operation == "open_raw_photo" {
                guard !dirty else { throw RapidRawError.message("Save the current adjustments before opening another photo.") }
                guard let path = request["path"] as? String, !path.isEmpty, !path.hasPrefix("/") else {
                    throw RapidRawError.message("Provide a RAW photo path relative to the project Assets folder.")
                }
                let source = projectAssets.appendingPathComponent(path).resolvingSymlinksInPath().standardizedFileURL
                guard source.pathComponents.starts(with: projectAssets.pathComponents),
                      source.pathComponents.count > projectAssets.pathComponents.count else {
                    throw RapidRawError.message("Choose a RAW photo under the project Assets folder.")
                }
                let opened = try open(source)
                return ["documentId": opened.id, "name": source.lastPathComponent]
            }
            guard let document, request["documentId"] as? String == document.id else {
                throw RapidRawError.message("The RAW photo changed. Inspect the active photo again.")
            }
            guard preview != nil else { throw RapidRawError.message("Wait for a valid RAW preview before editing or saving.") }
            switch operation {
            case "set_raw_adjustment":
                guard let name = request["adjustment"] as? String, let field = RapidRawAdjustment(rawValue: name),
                      let number = request["value"] as? NSNumber, CFGetTypeID(number) != CFBooleanGetTypeID(),
                      field.range.contains(number.doubleValue) else {
                    throw RapidRawError.message("Provide a supported adjustment and a value in its range.")
                }
                change(field, to: number.doubleValue)
                return ["documentId": document.id, "adjustment": name, "value": number.doubleValue, "dirty": dirty]
            case "save_raw_adjustments":
                try save()
                return ["documentId": document.id, "saved": true]
            default:
                throw RapidRawError.message("Choose a supported RapidRAW operation.")
            }
        } catch {
            return ["error": error.localizedDescription]
        }
    }
}

private struct RapidRawView: View {
    @ObservedObject var workspace: RapidRawWorkspace
    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 6) {
                Button("Open RAW…", action: workspace.browse)
                Button("Open in RapidRAW", action: workspace.openInRapidRaw)
                    .disabled(workspace.dirty)
                    .help(workspace.dirty ? "Save adjustments before opening RapidRAW." : "Open the full RapidRAW editor.")
                Button("Save Adjustments", action: workspace.saveFromPanel).disabled(!workspace.dirty)
                Button("Export JPEG…", action: workspace.exportJPEG)
                    .disabled(workspace.preview == nil || workspace.exporting)
                Button("Crop") { workspace.cropping = true }
                    .disabled(!workspace.previewReady || workspace.cropping)
                Button("Undo", action: workspace.undo).disabled(!workspace.canUndo)
                Button("Redo", action: workspace.redo).disabled(!workspace.canRedo)
                Spacer()
                if let document = workspace.document {
                    Text(document.source.lastPathComponent + (document.dirty ? " •" : "")).lineLimit(1)
                    if let preview = workspace.preview {
                        Text("\(preview.width.formatted()) × \(preview.height.formatted())")
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                    }
                }
            }
            .buttonStyle(LuciaMediaButtonStyle())
            .padding(8)
            Divider()
            HStack(spacing: 0) {
                RapidRawSources(folder: workspace.sourceFolder, photos: workspace.sourcePhotos,
                                selected: workspace.document?.source,
                                browse: workspace.browseFolder, open: workspace.openFromPanel)
                Divider()
                VStack(spacing: 0) {
                    ZStack {
                        Color(white: 0.12)
                        if let preview = workspace.preview, let document = workspace.document {
                            if workspace.cropping {
                                RapidRawCropView(preview: preview, apply: workspace.applyCrop) {
                                    workspace.cropping = false
                                }
                            } else {
                                RapidRawZoomView(image: workspace.interactivePreview ?? preview.image,
                                                 size: CGSize(width: preview.width, height: preview.height),
                                                 documentID: document.id)
                                    .padding(16)
                                    .accessibilityLabel("RAW Preview")
                                    .help("Scroll or pinch to zoom. Drag to pan. Double-click to toggle zoom.")
                            }
                        } else if workspace.rendering {
                            ProgressView("Rendering RAW preview…")
                        } else {
                            Text("Drop a RAW photo here or choose Open RAW.").foregroundStyle(.secondary)
                        }
                    }
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .overlay(alignment: .bottomLeading) {
                        if !workspace.status.isEmpty || !workspace.exportStatus.isEmpty {
                            VStack(alignment: .leading) {
                                if !workspace.status.isEmpty { Text(workspace.status) }
                                if !workspace.exportStatus.isEmpty { Text(workspace.exportStatus) }
                            }
                            .foregroundStyle(.secondary)
                            .padding(8)
                            .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 6))
                            .padding(12)
                        }
                    }
                    if !workspace.sourcePhotos.isEmpty {
                        Divider()
                        RapidRawFilmstrip(photos: workspace.sourcePhotos, selected: workspace.document?.source,
                                          open: workspace.openFromPanel)
                    }
                }
                Divider()
                ScrollView {
                    VStack(alignment: .leading, spacing: 16) {
                        Picker("Tone Mapper", selection: Binding(
                            get: { workspace.toneMapper }, set: workspace.changeToneMapper)) {
                            Text("Basic").tag("basic")
                            Text("AgX").tag("agx")
                        }
                        .pickerStyle(.segmented)
                        adjustmentSection("Light", fields: RapidRawAdjustment.light)
                        Text("Curves").fontWeight(.semibold)
                        RapidRawCurveEditor(points: workspace.curve, preview: workspace.previewCurve,
                                            change: workspace.changeCurve)
                            .id(workspace.document?.id)
                        adjustmentSection("Color", fields: RapidRawAdjustment.color)
                        adjustmentSection("Detail", fields: RapidRawAdjustment.detail)
                        adjustmentSection("Effects", fields: RapidRawAdjustment.effects)
                        Text("Transform").fontWeight(.semibold)
                        VStack(alignment: .leading) {
                            VStack(alignment: .leading) {
                                Button("Rotate Clockwise", action: workspace.rotateClockwise)
                                HStack {
                                    Button("Flip Horizontal") { workspace.flip("flipHorizontal") }
                                    Button("Flip Vertical") { workspace.flip("flipVertical") }
                                }
                            }
                            .disabled(workspace.hasCrop)
                            .help(workspace.hasCrop ? "Reset the crop before rotating or flipping the photo." : "")
                            Button("Reset Crop", action: workspace.resetCrop).disabled(!workspace.hasCrop)
                        }.buttonStyle(LuciaMediaButtonStyle())
                    }.padding(12)
                }
                .frame(width: 276)
                .background(Color(white: 0.145))
                .disabled(workspace.preview == nil || workspace.cropping)
            }
        }
        .font(.system(size: 13))
        .background(Color(white: 0.145))
        .preferredColorScheme(.dark)
    }

    private func adjustmentSection(_ title: String, fields: [RapidRawAdjustment]) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(title).fontWeight(.semibold)
            ForEach(fields) { field in
                RapidRawSlider(field: field, workspace: workspace)
            }
        }
    }
}

private struct RapidRawSlider: View {
    let field: RapidRawAdjustment
    @ObservedObject var workspace: RapidRawWorkspace
    var body: some View {
        let title = field.title
        let value = workspace.value(field)
        HStack(spacing: 8) {
            Text(title)
                .foregroundStyle(.secondary)
                .frame(width: 78, alignment: .leading)
            RapidRawTrack(
                title: title,
                value: value,
                range: field.range,
                onValue: { value, tracking in
                    let stepped = min(max((value / field.step).rounded() * field.step,
                                          field.range.lowerBound), field.range.upperBound)
                    if tracking {
                        workspace.previewChange(field, to: stepped)
                    } else {
                        workspace.change(field, to: stepped)
                    }
                },
                onCommit: { workspace.commitChange(field) }
            )
            .frame(height: 20)
            Text(value.formatted(.number.precision(.fractionLength(field.step < 1 ? 2 : 0))))
                .monospacedDigit()
                .lineLimit(1)
                .frame(width: 46, height: 24, alignment: .trailing)
                .padding(.trailing, 6)
                .background(Color.black.opacity(0.17), in: RoundedRectangle(cornerRadius: 5))
                .accessibilityHidden(true)
        }
    }
}

public typealias RapidRawPreviewCallback = @convention(c) (UnsafePointer<CChar>?, UnsafePointer<UInt8>?, UInt32, UInt32, Int) -> Void

@_cdecl("LuciaCreateProjectMediaWorkspace")
public func createRapidRawWorkspace(_ bundle: UnsafePointer<CChar>, _ assets: UnsafePointer<CChar>,
                                    _ preview: RapidRawPreviewCallback?) -> UnsafeMutableRawPointer? {
    let address = MainActor.assumeIsolated {
        let state = RapidRawWorkspace(projectAssets: URL(fileURLWithPath: String(cString: assets)))
        let view = RapidRawDropView(rootView: RapidRawView(workspace: state))
        view.openPhoto = state.openFromPanel
        let host = LuciaMediaWorkspaceHost(view: view) { state.confirmClose() }
        host.documentCommand = state.command
        return UInt(bitPattern: Unmanaged.passRetained(host).toOpaque())
    }
    return UnsafeMutableRawPointer(bitPattern: address)
}

@_cdecl("LuciaPlaceMediaWorkspace")
public func placeRapidRawWorkspace(_ handle: UnsafeMutableRawPointer, _ window: UnsafeMutableRawPointer?,
                                   _ x: Double, _ y: Double, _ width: Double, _ height: Double) {
    MainActor.assumeIsolated {
        let view = Unmanaged<LuciaMediaWorkspaceHost>.fromOpaque(handle).takeUnretainedValue().view
        guard let window, let content = Unmanaged<NSWindow>.fromOpaque(window).takeUnretainedValue().contentView else {
            view.isHidden = true
            return
        }
        if view.superview !== content {
            view.removeFromSuperview()
            content.addSubview(view, positioned: .above, relativeTo: nil)
        }
        let top = content.isFlipped ? y : content.bounds.height - y - height
        let frame = NSRect(x: x, y: top, width: width, height: height)
        if view.frame != frame { view.frame = frame }
        view.isHidden = false
    }
}

@_cdecl("LuciaDestroyMediaWorkspace")
public func destroyRapidRawWorkspace(_ handle: UnsafeMutableRawPointer) {
    MainActor.assumeIsolated {
        Unmanaged<LuciaMediaWorkspaceHost>.fromOpaque(handle).takeRetainedValue().view.removeFromSuperview()
    }
}
