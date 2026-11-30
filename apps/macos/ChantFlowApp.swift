import SwiftUI
import AppKit
import CoreText
import CWordCore
import UniformTypeIdentifiers

func documentFont(_ style: CWTextStyle) -> CTFont {
    let size = CGFloat(style.font_size)
    let family = style.font_family.map { String(cString: $0) } ?? "sans-serif"
    let base: CTFont
    switch family {
    case "sans-serif":
        base = CTFontCreateUIFontForLanguage(.system, size, nil)
            ?? CTFontCreateWithName("Helvetica" as CFString, size, nil)
    case "serif":
        base = CTFontCreateWithName("Times New Roman" as CFString, size, nil)
    case "monospace":
        base = CTFontCreateWithName("Menlo" as CFString, size, nil)
    default:
        base = CTFontCreateWithName(family as CFString, size, nil)
    }
    var traits: CTFontSymbolicTraits = []
    if style.bold != 0 { traits.insert(.traitBold) }
    if style.italic != 0 { traits.insert(.traitItalic) }
    guard !traits.isEmpty else { return base }
    return CTFontCreateCopyWithSymbolicTraits(base, size, nil, traits, traits) ?? base
}
private let measureDocumentText: CWMeasureText = { text, length, style in
    guard let text, let style else { return -1 }
    let bytes = UnsafeRawBufferPointer(start: text, count: length)
    let string = String(decoding: bytes, as: UTF8.self)
    let attributes = [NSAttributedString.Key(kCTFontAttributeName as String): documentFont(style.pointee)]
    let line = CTLineCreateWithAttributedString(NSAttributedString(string: string, attributes: attributes))
    return Float(CTLineGetTypographicBounds(line, nil, nil, nil))
}

@main
struct ChantFlowApp: App {
    var body: some Scene {
        WindowGroup("ChantFlow") {
            EditorView()
                .frame(minWidth: 820, minHeight: 640)
        }
        .windowStyle(.titleBar)
        .commands {
            ChantFlowDocumentCommands()
        }
    }
}

private struct EditorCommandTarget: Equatable {
    let engine: EditorEngine
    static func == (lhs: Self, rhs: Self) -> Bool { lhs.engine === rhs.engine }
}

private struct EditorCommandTargetKey: FocusedValueKey {
    typealias Value = EditorCommandTarget
}

private extension FocusedValues {
    var editorCommandTarget: EditorCommandTarget? {
        get { self[EditorCommandTargetKey.self] }
        set { self[EditorCommandTargetKey.self] = newValue }
    }
}

private struct ChantFlowDocumentCommands: Commands {
    @FocusedValue(\.editorCommandTarget) private var target

    var body: some Commands {
        CommandGroup(replacing: .newItem) {
            Button("New") { target?.engine.newDocument() }
                .keyboardShortcut("n", modifiers: .command)
            Button("Open…") { target?.engine.chooseDocument() }
                .keyboardShortcut("o", modifiers: .command)
        }
        CommandGroup(replacing: .saveItem) {
            Button("Save") { _ = target?.engine.saveDocument() }
                .keyboardShortcut("s", modifiers: .command)
                .disabled(target == nil)
            Button("Save As…") { _ = target?.engine.saveDocumentAs() }
                .keyboardShortcut("s", modifiers: [.command, .shift])
                .disabled(target == nil)
        }
    }
}

enum EditorTextTarget: Hashable {
    case paragraph(UInt32)
    case cell(table: UInt32, row: UInt32, column: UInt32)

    var address: CWTextTarget {
        switch self {
        case .paragraph(let block):
            CWTextTarget(type: CW_ITEM_TEXT, block_index: block, row: 0, column: 0)
        case .cell(let table, let row, let column):
            CWTextTarget(type: CW_ITEM_TABLE_CELL, block_index: table, row: row, column: column)
        }
    }
}

@MainActor
final class EditorEngine: ObservableObject {
    nonisolated(unsafe) private var document: OpaquePointer
    nonisolated(unsafe) private var layout: OpaquePointer?
    nonisolated(unsafe) private var preview: OpaquePointer?
    @Published private(set) var revision = 0
    @Published private(set) var requestedParagraph: UInt32?
    @Published private(set) var formatting: InlineFormat?
    @Published private(set) var selectedImage: PageImage?
    @Published private(set) var imageMessage: String?
    @Published private(set) var documentURL: URL?
    @Published private(set) var isDirty = false
    private var images: [String: ImageAsset] = [:]
    weak var editor: InlinePageView?

    init() {
        guard let document = cw_document_create() else { fatalError("Unable to create document") }
        self.document = document
        cw_document_set_text_measurer(document, measureDocumentText)
        buildWelcomeDocument()
        relayout(marksDirty: false)
        isDirty = false
    }

    deinit {
        if let preview { cw_layout_destroy(preview) }
        if let layout { cw_layout_destroy(layout) }
        cw_document_destroy(document)
    }

    private var displayedLayout: OpaquePointer? { preview ?? layout }

    var displayName: String { documentURL?.lastPathComponent ?? "Untitled" }

    var pageCount: Int {
        _ = revision
        return displayedLayout.map { Int(cw_layout_page_count($0)) } ?? 0
    }

    var pageSetup: CWPageSetup {
        displayedLayout.map { cw_layout_page_setup($0) } ?? cw_page_setup_letter()
    }

    func itemCount(page: Int) -> Int {
        guard let layout = displayedLayout else { return 0 }
        return Int(cw_layout_item_count(layout, page))
    }

    func item(page: Int, index: Int) -> CWLayoutItem? {
        guard let layout = displayedLayout, let pointer = cw_layout_item(layout, page, index) else { return nil }
        return pointer.pointee
    }

    func newDocument() {
        guard confirmReplacingDocument(), let fresh = cw_document_create() else { return }
        replaceDocument(with: fresh, url: nil, buildWelcome: true)
    }

    func chooseDocument() {
        guard confirmReplacingDocument() else { return }
        let panel = NSOpenPanel()
        panel.title = "Open ChantFlow Document"
        panel.allowedContentTypes = [UTType(filenameExtension: "cfd") ?? .data]
        panel.allowsMultipleSelection = false
        guard panel.runModal() == .OK, let url = panel.url else { return }
        openDocument(at: url)
    }

    @discardableResult
    func saveDocument() -> Bool {
        guard let documentURL, documentURL.pathExtension.lowercased() == "cfd" else {
            return saveDocumentAs()
        }
        return writeDocument(to: documentURL)
    }

    @discardableResult
    func saveDocumentAs() -> Bool {
        let panel = NSSavePanel()
        panel.title = "Save ChantFlow Document"
        panel.allowedContentTypes = [UTType(filenameExtension: "cfd") ?? .data]
        let name = documentURL?.deletingPathExtension().lastPathComponent ?? "Untitled"
        panel.nameFieldStringValue = name + ".cfd"
        guard panel.runModal() == .OK, let url = panel.url else { return false }
        return writeDocument(to: url)
    }

    private func openDocument(at url: URL) {
        do {
            let data = try Data(contentsOf: url, options: .mappedIfSafe)
            guard data.count <= 1024 * 1024 * 1024 else { throw CocoaError(.fileReadTooLarge) }
            let loaded = data.withUnsafeBytes { bytes in
                cw_document_deserialize(bytes.baseAddress, bytes.count)
            }
            guard let loaded else { throw CocoaError(.fileReadCorruptFile) }
            guard let validation = cw_document_layout(loaded) else {
                cw_document_destroy(loaded)
                throw CocoaError(.fileReadCorruptFile)
            }
            cw_layout_destroy(validation)
            replaceDocument(with: loaded, url: url, buildWelcome: false)
            imageMessage = nil
        } catch {
            showDocumentError(title: "Open Document", message: "“\(url.lastPathComponent)” isn’t a valid ChantFlow document.")
        }
    }

    private func writeDocument(to url: URL) -> Bool {
        var pointer: UnsafeMutableRawPointer?
        var count = 0
        guard cw_document_serialize(document, &pointer, &count) != 0, let pointer else {
            showDocumentError(title: "Save Document", message: "The document couldn’t be prepared for saving.")
            return false
        }
        let data = Data(bytes: pointer, count: count)
        cw_document_serialized_data_destroy(pointer)
        do {
            try data.write(to: url, options: .atomic)
            documentURL = url
            isDirty = false
            imageMessage = "Saved \(url.lastPathComponent)"
            return true
        } catch {
            showDocumentError(title: "Save Document", message: "The document couldn’t be saved.")
            return false
        }
    }

    private func confirmReplacingDocument() -> Bool {
        guard isDirty else { return true }
        let alert = NSAlert()
        alert.messageText = "Do you want to save changes to \(displayName)?"
        alert.informativeText = "Your changes will be lost if you don’t save them."
        alert.addButton(withTitle: "Save")
        alert.addButton(withTitle: "Cancel")
        alert.addButton(withTitle: "Don’t Save")
        switch alert.runModal() {
        case .alertFirstButtonReturn: return saveDocument()
        case .alertThirdButtonReturn: return true
        default: return false
        }
    }

    private func replaceDocument(with replacement: OpaquePointer, url: URL?, buildWelcome: Bool) {
        if let preview { cw_layout_destroy(preview); self.preview = nil }
        if let layout { cw_layout_destroy(layout); self.layout = nil }
        cw_document_destroy(document)
        document = replacement
        cw_document_set_text_measurer(document, measureDocumentText)
        images.removeAll()
        selectedImage = nil
        requestedParagraph = nil
        formatting = nil
        documentURL = url
        if buildWelcome { buildWelcomeDocument() }
        relayout(marksDirty: false)
        restoreEmbeddedImages()
        isDirty = false
    }

    private func restoreEmbeddedImages() {
        guard let layout else { return }
        for page in 0..<Int(cw_layout_page_count(layout)) {
            for index in 0..<Int(cw_layout_item_count(layout, page)) {
                guard let item = cw_layout_item(layout, page, index)?.pointee,
                      item.type == CW_ITEM_IMAGE, let bytes = item.image_data,
                      item.image_data_size > 0 else { continue }
                let resource = item.resource.map(String.init(cString:)) ?? ""
                guard images[resource] == nil else { continue }
                let name = item.image_description.map(String.init(cString:)).flatMap { $0.isEmpty ? nil : $0 }
                    ?? "Image"
                images[resource] = ImageAsset(data: Data(bytes: bytes, count: item.image_data_size), name: name)
            }
        }
    }

    private func showDocumentError(title: String, message: String) {
        let alert = NSAlert()
        alert.messageText = title
        alert.informativeText = message
        alert.alertStyle = .warning
        alert.runModal()
    }

    func beginEdit(_ target: EditorTextTarget) -> DocumentTextEdit? {
        cw_text_edit_begin(document, target.address).map(DocumentTextEdit.init)
    }

    func updateFormatting(_ value: InlineFormat?) {
        if formatting != value { formatting = value }
    }

    func showPreview(_ edit: DocumentTextEdit) -> Bool {
        guard let updated = cw_text_edit_preview(edit.handle) else { return false }
        if let preview { cw_layout_destroy(preview) }
        preview = updated
        revision &+= 1
        return true
    }

    func clearPreview() {
        guard let preview else { return }
        cw_layout_destroy(preview)
        self.preview = nil
        revision &+= 1
    }

    func apply(_ edit: DocumentTextEdit) -> Bool {
        guard let updated = cw_text_edit_commit(edit.handle) else { return false }
        installLayout(updated)
        return true
    }

    func appendParagraph() {
        selectImage(nil)
        var style = cw_text_style_default()
        style.font_size = 13
        let paragraph = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 4, 12)
        guard paragraph != .max else { return }
        _ = cw_paragraph_append_text(document, paragraph, "", style)
        relayout()
        requestedParagraph = UInt32(exactly: paragraph)
    }

    func appendTable(welcome: Bool = false) {
        let columns: [Float] = [1, 2, 1]
        let table = columns.withUnsafeBufferPointer {
            cw_document_append_table(document, 4, columns.count, $0.baseAddress)
        }
        guard table != .max else { return }
        _ = cw_table_set_header_rows(document, table, 1)
        var header = cw_text_style_default()
        header.bold = 1
        header.foreground = CWColor(r: 30, g: 55, b: 95, a: 255)
        let body = cw_text_style_default()
        let headerFill = CWColor(r: 226, g: 234, b: 248, a: 255)
        let bodyFill = CWColor(r: 255, g: 255, b: 255, a: 255)
        let values = welcome ? [
            ["Feature", "Shared engine implementation", "Status"],
            ["Text", "Rich UTF-8 style runs", "Ready"],
            ["Pages", "Automatic line and page breaks", "Ready"],
            ["Tables", "Weighted columns and repeated headers", "Ready"]
        ] : Array(repeating: Array(repeating: "", count: columns.count), count: 4)
        for row in values.indices {
            for column in values[row].indices {
                values[row][column].withCString { text in
                    _ = cw_table_set_cell(document, table, row, column, text,
                                          row == 0 ? header : body,
                                          row == 0 ? headerFill : bodyFill)
                }
            }
        }
        relayout()
    }

    func imageAsset(_ resource: String) -> ImageAsset? { images[resource] }

    var selectedImageIsGABC: Bool {
        selectedImage.flatMap { GABCImageMetadata.source(from: $0.metadata) } != nil
    }

    func openGABCEditor(editingSelectedImage: Bool = false) {
        let image = editingSelectedImage && selectedImageIsGABC ? selectedImage : nil
        GABCEditorWindows.open(for: self, image: image)
    }

    func selectImage(_ id: UInt32?) {
        guard let id else {
            if selectedImage != nil { selectedImage = nil }
            return
        }
        for page in 0..<pageCount {
            for index in 0..<itemCount(page: page) {
                if let item = item(page: page, index: index), item.type == CW_ITEM_IMAGE,
                   item.block_index == id {
                    selectedImage = PageImage(item, page: page)
                    return
                }
            }
        }
        selectedImage = nil
    }

    func importImages(_ assets: [ImageAsset], at location: ImageDropLocation?, standalone: Bool = false) -> Bool {
        guard !assets.isEmpty else {
            imageMessage = "No supported images found."
            return false
        }
        var selected: UInt32?
        for (index, asset) in assets.enumerated() {
            let available = CGFloat(pageSetup.width - pageSetup.margin_left - pageSetup.margin_right)
            let width = min(available * 0.44, CGFloat(asset.pixels.width), 240)
            var options = cw_image_options_default(Float(width), Float(width / asset.aspect))
            if let location {
                let offset = CGFloat(index) * 16
                let point = CGPoint(x: location.point.x + offset, y: location.point.y + offset)
                let destination = ImageDropLocation(page: location.page, point: point,
                                                    anchor: location.anchor, anchorY: location.anchorY)
                destination.position(&options, placement: standalone || location.anchor == nil
                                     ? CW_IMAGE_ON_PAGE : CW_IMAGE_WITH_TEXT)
                options.wrap = CW_IMAGE_AROUND
            }
            let token = UUID().uuidString
            let block = token.withCString { key in
                asset.name.withCString { label in cw_document_add_image(document, key, label, options) }
            }
            guard let id = UInt32(exactly: block) else { continue }
            asset.original.withUnsafeBytes {
                _ = cw_document_set_image_data(document, block, $0.baseAddress, $0.count)
            }
            images[token] = asset
            selected = id
        }
        guard let selected else {
            imageMessage = "The image couldn’t be added."
            return false
        }
        imageMessage = nil
        relayout()
        selectImage(selected)
        return true
    }

    func updateSelectedImage(_ options: CWImageOptions) {
        guard let image = selectedImage else { return }
        let block = Int(image.id)
        var previous = CWImageOptions()
        guard cw_document_image_options(document, block, &previous) != 0,
              cw_document_set_image_options(document, block, options) != 0 else { return }
        guard let updated = cw_document_layout(document) else {
            _ = cw_document_set_image_options(document, block, previous)
            imageMessage = "The image change couldn’t be applied."
            return
        }
        installLayout(updated)
    }

    func describeSelectedImage(_ description: String) {
        guard let image = selectedImage, !description.utf8.contains(0) else { return }
        if description.withCString({ cw_document_set_image_description(document, Int(image.id), $0) }) != 0 {
            relayout()
        }
    }

    func deleteSelectedImage() {
        guard let image = selectedImage, cw_document_remove_image(document, Int(image.id)) != 0 else { return }
        images.removeValue(forKey: image.resource)
        selectImage(nil)
        relayout()
    }

    func moveSelectedImageLayer(by direction: Int) {
        guard let image = selectedImage else { return }
        var siblings = (0..<itemCount(page: image.page)).compactMap { index -> PageImage? in
            guard let item = item(page: image.page, index: index), item.type == CW_ITEM_IMAGE else { return nil }
            let candidate = PageImage(item, page: image.page)
            return candidate.behindText == image.behindText ? candidate : nil
        }.sorted {
            $0.options.layer == $1.options.layer ? $0.id < $1.id : $0.options.layer < $1.options.layer
        }
        guard let index = siblings.firstIndex(where: { $0.id == image.id }),
              siblings.indices.contains(index + direction) else { return }
        siblings.swapAt(index, index + direction)
        for (index, candidate) in siblings.enumerated() {
            var options = candidate.options
            options.layer = Int32(clamping: index)
            _ = cw_document_set_image_options(document, Int(candidate.id), options)
        }
        relayout()
    }

    func saveOriginalImage() {
        guard let image = selectedImage, let asset = imageAsset(image.resource) else { return }
        let panel = NSSavePanel()
        panel.title = "Save Original Image"
        if let type = asset.type { panel.allowedContentTypes = [type] }
        panel.nameFieldStringValue = asset.name + (asset.type?.preferredFilenameExtension.map { "." + $0 } ?? "")
        guard panel.runModal() == .OK, let url = panel.url else { return }
        do {
            try asset.original.write(to: url, options: .atomic)
            imageMessage = nil
        } catch {
            imageMessage = "The original image couldn’t be saved."
        }
    }

    func chooseImage(replacing: Bool = false) {
        let location = editor?.imageInsertionLocation()
        let panel = NSOpenPanel()
        panel.title = replacing ? "Replace Image" : "Add Images"
        panel.allowedContentTypes = [.image]
        panel.allowsMultipleSelection = !replacing
        guard panel.runModal() == .OK else { return }
        let assets = panel.urls.compactMap(ImageAsset.init(url:))
        if replacing, let asset = assets.first, let selected = selectedImage {
            replaceImage(selected, asset: asset)
        } else if !replacing {
            editor?.prepareImageSelection()
            _ = importImages(assets, at: location)
        } else {
            imageMessage = "The replacement couldn’t be opened."
        }
    }

    private func replaceImage(_ image: PageImage, asset: ImageAsset) {
        let token = UUID().uuidString
        let block = Int(image.id)
        guard token.withCString({ cw_document_replace_image(document, block, $0) }) != 0 else { return }
        asset.original.withUnsafeBytes {
            _ = cw_document_set_image_data(document, block, $0.baseAddress, $0.count)
        }
        var options = image.options
        let aspect = image.frame.width / image.frame.height
        options.crop_width = Float(min(1, aspect / asset.aspect))
        options.crop_height = Float(min(1, asset.aspect / aspect))
        options.crop_x = (1 - options.crop_width) / 2
        options.crop_y = (1 - options.crop_height) / 2
        _ = cw_document_set_image_options(document, block, options)
        images[token] = asset
        images.removeValue(forKey: image.resource)
        imageMessage = nil
        relayout()
    }

    func saveGABCImage(png: Data, source: String, replacing block: UInt32?) -> Bool {
        guard !source.utf8.contains(0),
              let asset = ImageAsset(data: png, name: chantName(in: source)),
              let metadata = GABCImageMetadata(source: source).encoded else { return false }
        let token = UUID().uuidString
        let description = "Gregorian chant: \(asset.name)"

        if let block, let image = pageImage(id: block) {
            let updated = token.withCString { cw_document_replace_image(document, Int(block), $0) }
            guard updated != 0,
                  metadata.withCString({ cw_document_set_image_metadata(document, Int(block), $0) }) != 0,
                  description.withCString({ cw_document_set_image_description(document, Int(block), $0) }) != 0
            else { return false }
            asset.original.withUnsafeBytes {
                _ = cw_document_set_image_data(document, Int(block), $0.baseAddress, $0.count)
            }
            var options = image.options
            options.height = Float(CGFloat(options.width) / asset.aspect)
            options.crop_x = 0
            options.crop_y = 0
            options.crop_width = 1
            options.crop_height = 1
            guard cw_document_set_image_options(document, Int(block), options) != 0 else { return false }
            images[token] = asset
            images.removeValue(forKey: image.resource)
            imageMessage = nil
            relayout()
            selectImage(block)
            return true
        }

        let available = CGFloat(pageSetup.width - pageSetup.margin_left - pageSetup.margin_right)
        let width = min(available, max(180, CGFloat(asset.pixels.width) * 0.375))
        var options = cw_image_options_default(Float(width), Float(width / asset.aspect))
        options.placement = CW_IMAGE_IN_FLOW
        options.wrap = CW_IMAGE_ABOVE_BELOW
        options.alignment = CW_ALIGN_CENTER
        let created = token.withCString { key in
            description.withCString { label in cw_document_add_image(document, key, label, options) }
        }
        guard let id = UInt32(exactly: created),
              metadata.withCString({ cw_document_set_image_metadata(document, created, $0) }) != 0 else {
            if created != .max { _ = cw_document_remove_image(document, created) }
            return false
        }
        asset.original.withUnsafeBytes {
            _ = cw_document_set_image_data(document, created, $0.baseAddress, $0.count)
        }
        images[token] = asset
        imageMessage = nil
        relayout()
        selectImage(id)
        return true
    }

    private func pageImage(id: UInt32) -> PageImage? {
        for page in 0..<pageCount {
            for index in 0..<itemCount(page: page) {
                guard let item = item(page: page, index: index), item.type == CW_ITEM_IMAGE,
                      item.block_index == id else { continue }
                return PageImage(item, page: page)
            }
        }
        return nil
    }

    private func chantName(in source: String) -> String {
        for line in source.split(whereSeparator: \Character.isNewline) {
            let trimmed = line.trimmingCharacters(in: .whitespaces)
            guard trimmed.lowercased().hasPrefix("name:") else { continue }
            let name = trimmed.dropFirst(5).trimmingCharacters(in: .whitespaces)
                .trimmingCharacters(in: CharacterSet(charactersIn: ";"))
            if !name.isEmpty { return name }
        }
        return "Chant"
    }

    private func buildWelcomeDocument() {
        var title = cw_text_style_default()
        title.font_size = 30
        title.bold = 1
        title.foreground = CWColor(r: 32, g: 63, b: 112, a: 255)
        var body = cw_text_style_default()
        body.font_size = 13
        var accent = body
        accent.bold = 1
        accent.foreground = CWColor(r: 183, g: 54, b: 83, a: 255)

        let heading = cw_document_append_paragraph(document, CW_ALIGN_CENTER, 4, 20)
        "ChantFlow".withCString { _ = cw_paragraph_append_text(document, heading, $0, title) }
        let intro = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 0, 14)
        "A native macOS editor powered by a portable ".withCString {
            _ = cw_paragraph_append_text(document, intro, $0, body)
        }
        "C layout engine".withCString { _ = cw_paragraph_append_text(document, intro, $0, accent) }
        ". The same document model and pagination snapshots feed the Qt frontend on Windows and Linux.".withCString {
            _ = cw_paragraph_append_text(document, intro, $0, body)
        }
        appendTable(welcome: true)
    }

    private func relayout(marksDirty: Bool = true) {
        guard let updated = cw_document_layout(document) else { return }
        installLayout(updated, marksDirty: marksDirty)
    }

    private func installLayout(_ updated: OpaquePointer, marksDirty: Bool = true) {
        if let preview {
            cw_layout_destroy(preview)
            self.preview = nil
        }
        if let layout { cw_layout_destroy(layout) }
        layout = updated
        if marksDirty { isDirty = true }
        revision &+= 1
        if let id = selectedImage?.id { selectImage(id) }
    }

}

final class DocumentTextEdit {
    let handle: OpaquePointer

    init(_ handle: OpaquePointer) {
        self.handle = handle
    }

    deinit { cw_text_edit_destroy(handle) }

    var text: String {
        cw_text_edit_text(handle).map { String(cString: $0) } ?? ""
    }

    func replace(_ bytes: Range<Int>, with text: String) -> Bool {
        guard !text.utf8.contains(0) else { return false }
        return text.withCString { cw_text_edit_replace(handle, bytes.lowerBound, bytes.count, $0) != 0 }
    }

    func formatting(in bytes: Range<Int>) -> InlineFormat? {
        var style = cw_text_style_default()
        var mixed: CWStyleFields = 0
        guard cw_text_edit_style(handle, bytes.lowerBound, bytes.count, &style, &mixed) != 0 else { return nil }
        return InlineFormat(style, alignment: cw_text_edit_alignment(handle), mixed: mixed)
    }

    func format(_ bytes: Range<Int>, as format: InlineFormat, fields: CWStyleFields) -> Bool {
        format.withStyle { cw_text_edit_format(handle, bytes.lowerBound, bytes.count, $0, fields) != 0 }
    }

    func align(_ choice: TextAlignmentChoice) -> Bool {
        cw_text_edit_set_alignment(handle, choice.core) != 0
    }
}

struct EditorView: View {
    @StateObject private var engine = EditorEngine()
    @State private var showsImageOptions = false

    var body: some View {
        VStack(spacing: 0) {
            formattingBar
            Divider()
            PaginatedEditor(engine: engine)
            Divider()
            HStack {
                Text("\(engine.pageCount) \(engine.pageCount == 1 ? "page" : "pages")")
                Spacer()
                Text(engine.imageMessage ?? (engine.selectedImage == nil ? "Click text to edit" :
                                             "Drag to move · Drag a corner to resize"))
            }
            .font(.caption)
            .foregroundStyle(.secondary)
            .padding(.horizontal, 14)
            .frame(height: 28)
        }
        .focusedSceneValue(\.editorCommandTarget, EditorCommandTarget(engine: engine))
        .navigationTitle(engine.displayName + (engine.isDirty ? " — Edited" : ""))
    }

    private var formattingBar: some View {
        HStack(spacing: 10) {
            if engine.selectedImage != nil {
                if engine.selectedImageIsGABC {
                    Button("Edit GABC", systemImage: "music.note.list") {
                        engine.openGABCEditor(editingSelectedImage: true)
                    }
                }
                Button("Image Options", systemImage: "slider.horizontal.3") { showsImageOptions.toggle() }
                    .popover(isPresented: $showsImageOptions, arrowEdge: .bottom) {
                        ImageInspector(engine: engine)
                    }
                Button("Rotate", systemImage: "rotate.right") {
                    if var options = engine.selectedImage?.options {
                        options.rotation = (options.rotation + 90).truncatingRemainder(dividingBy: 360)
                        engine.updateSelectedImage(options)
                    }
                }
            } else {
                CharacterFormatBar(format: engine.formatting ?? InlineFormat()) { engine.editor?.applyFormat($0) }
                    .disabled(engine.formatting == nil)
            }
            Divider().frame(height: 22)
            Button("Paragraph", systemImage: "paragraphsign") { engine.appendParagraph() }
                .keyboardShortcut(.return, modifiers: [.command])
            Button("Table", systemImage: "tablecells") { engine.appendTable() }
            Button("Image", systemImage: "photo") { engine.chooseImage() }
            Button("GABC", systemImage: "music.note.list") { engine.openGABCEditor() }
            Spacer()
        }
        .buttonStyle(.bordered)
        .controlSize(.small)
        .padding(10)
    }
}
