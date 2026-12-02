import ImageIO
import SwiftUI

struct RapidRawSources: View {
    let folder: URL?
    let photos: [URL]
    let selected: URL?
    let browse: () -> Void
    let open: (URL) -> Void
    @State private var search = ""

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Text("Sources").fontWeight(.semibold)
                Spacer()
                Button("Open Folder…", action: browse).buttonStyle(LuciaMediaButtonStyle())
            }
            if let folder {
                Text(folder.lastPathComponent).lineLimit(1).help(folder.path)
                TextField("Filter Photos", text: $search)
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 2) {
                        ForEach(photos.filter(matchesSearch), id: \.self) { photo in
                            Button { open(photo) } label: {
                                Text(photo.lastPathComponent)
                                    .lineLimit(1)
                                    .frame(maxWidth: .infinity, alignment: .leading)
                                    .padding(6)
                                    .background(photo == selected ? LuciaMediaControls.accent.opacity(0.35) : .clear,
                                                in: RoundedRectangle(cornerRadius: 4))
                            }.buttonStyle(.plain)
                        }
                    }
                }
            } else {
                Text("Open a folder or photo to browse its RAW files.").foregroundStyle(.secondary)
                Spacer()
            }
        }
        .padding(10)
        .frame(width: 220)
    }

    private func matchesSearch(_ url: URL) -> Bool {
        search.isEmpty || url.lastPathComponent.localizedStandardContains(search)
    }
}

struct RapidRawFilmstrip: View {
    let photos: [URL]
    let selected: URL?
    let open: (URL) -> Void

    var body: some View {
        ScrollViewReader { reader in
            ScrollView(.horizontal) {
                LazyHStack(spacing: 8) {
                    ForEach(photos, id: \.self) { photo in
                        Button { open(photo) } label: {
                            RapidRawThumbnail(photo: photo, selected: photo == selected)
                        }
                        .buttonStyle(.plain)
                        .id(photo)
                    }
                }.padding(8)
            }
            .task(id: selected) {
                if let selected { reader.scrollTo(selected, anchor: .center) }
            }
        }
        .frame(height: 110)
        .accessibilityLabel("Filmstrip")
    }
}

private struct RapidRawThumbnail: View {
    let photo: URL
    let selected: Bool
    @State private var thumbnail: CGImage?

    var body: some View {
        VStack(spacing: 4) {
            ZStack {
                Color.black.opacity(0.25)
                if let thumbnail {
                    Image(decorative: thumbnail, scale: 1).resizable().scaledToFit()
                } else {
                    Image(systemName: "photo").foregroundStyle(.secondary)
                }
            }.frame(height: 64)
            Text(photo.lastPathComponent).lineLimit(1)
        }
        .padding(5)
        .frame(width: 116)
        .background(selected ? LuciaMediaControls.accent.opacity(0.35) : .clear,
                    in: RoundedRectangle(cornerRadius: 5))
        .task(id: photo) {
            let file = photo
            thumbnail = await Task.detached(priority: .utility) { Self.embeddedThumbnail(file) }.value
        }
    }

    nonisolated private static func embeddedThumbnail(_ file: URL) -> CGImage? {
        guard let source = CGImageSourceCreateWithURL(file as CFURL, nil) else { return nil }
        return CGImageSourceCreateThumbnailAtIndex(source, 0, [
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: 160,
        ] as CFDictionary)
    }
}
