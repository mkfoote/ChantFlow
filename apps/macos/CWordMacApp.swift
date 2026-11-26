import SwiftUI
import AppKit
import CoreText
import CWordCore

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
struct CWordMacApp: App {
    var body: some Scene {
        WindowGroup("CWord") {
            EditorView()
                .frame(minWidth: 820, minHeight: 640)
        }
        .windowStyle(.titleBar)
        .commands {
            CommandGroup(replacing: .newItem) { }
        }
    }
}

@MainActor
final class EditorEngine: ObservableObject {
    nonisolated(unsafe) private let document: OpaquePointer
    nonisolated(unsafe) private var layout: OpaquePointer?
    nonisolated(unsafe) private var preview: OpaquePointer?
    @Published private(set) var revision = 0
    @Published private(set) var requestedParagraph: UInt32?
    @Published var bold = false
    @Published var selectedColor = Color(red: 0.12, green: 0.12, blue: 0.14)

    init() {
        guard let document = cw_document_create() else { fatalError("Unable to create document") }
        self.document = document
        cw_document_set_text_measurer(document, measureDocumentText)
        buildWelcomeDocument()
        relayout()
    }

    deinit {
        if let preview { cw_layout_destroy(preview) }
        if let layout { cw_layout_destroy(layout) }
        cw_document_destroy(document)
    }

    private var displayedLayout: OpaquePointer? { preview ?? layout }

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

    func beginCellEdit(page: Int, at point: CGPoint) -> DocumentTextEdit? {
        var target = CWTextTarget()
        guard let layout,
              cw_layout_text_target_at(layout, page, Float(point.x), Float(point.y), &target) != 0,
              target.type == CW_ITEM_TABLE_CELL,
              let edit = cw_text_edit_begin(document, target) else { return nil }
        return DocumentTextEdit(edit)
    }

    func beginParagraphEdit(_ block: UInt32) -> DocumentTextEdit? {
        let target = CWTextTarget(type: CW_ITEM_TEXT, block_index: block, row: 0, column: 0)
        return cw_text_edit_begin(document, target).map(DocumentTextEdit.init)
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
        var style = cw_text_style_default()
        style.bold = bold ? 1 : 0
        style.font_size = 13
        style.foreground = colorComponents(selectedColor)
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

    func appendImage(_ path: String = "image-placeholder") {
        path.withCString { resource in
            _ = cw_document_append_image(document, resource, 320, 150, CW_ALIGN_CENTER)
        }
        relayout()
    }

    func chooseImage() {
        let panel = NSOpenPanel()
        panel.title = "Choose an image"
        panel.allowedContentTypes = [.image]
        panel.allowsMultipleSelection = false
        if panel.runModal() == .OK, let path = panel.url?.path {
            appendImage(path)
        }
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
        "CWord Processor".withCString { _ = cw_paragraph_append_text(document, heading, $0, title) }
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

    private func relayout() {
        guard let updated = cw_document_layout(document) else { return }
        installLayout(updated)
    }

    private func installLayout(_ updated: OpaquePointer) {
        if let preview {
            cw_layout_destroy(preview)
            self.preview = nil
        }
        if let layout { cw_layout_destroy(layout) }
        layout = updated
        revision &+= 1
    }

    private func colorComponents(_ color: Color) -> CWColor {
        let converted = NSColor(color).usingColorSpace(.deviceRGB) ?? .textColor
        return CWColor(r: UInt8(converted.redComponent * 255),
                       g: UInt8(converted.greenComponent * 255),
                       b: UInt8(converted.blueComponent * 255), a: 255)
    }
}

final class DocumentTextEdit: Identifiable {
    let handle: OpaquePointer

    init(_ handle: OpaquePointer) {
        self.handle = handle
    }

    deinit { cw_text_edit_destroy(handle) }

    var text: String {
        cw_text_edit_text(handle).map { String(cString: $0) } ?? ""
    }

    func update(_ text: String) -> Bool {
        guard !text.utf8.contains(0) else { return false }
        return text.withCString { cw_text_edit_update(handle, $0) != 0 }
    }

    func replace(_ bytes: Range<Int>, with text: String) -> Bool {
        guard !text.utf8.contains(0) else { return false }
        return text.withCString { cw_text_edit_replace(handle, bytes.lowerBound, bytes.count, $0) != 0 }
    }
}

struct EditorView: View {
    @StateObject private var engine = EditorEngine()
    @State private var edit: DocumentTextEdit?

    var body: some View {
        VStack(spacing: 0) {
            formattingBar
            Divider()
            PaginatedEditor(engine: engine) { edit = $0 }
            Divider()
            HStack {
                Text("\(engine.pageCount) \(engine.pageCount == 1 ? "page" : "pages")")
                Spacer()
                Text("Click text to edit")
            }
            .font(.caption)
            .foregroundStyle(.secondary)
            .padding(.horizontal, 14)
            .frame(height: 28)
        }
        .sheet(item: $edit) { session in
            TextEditSheet(edit: session) { engine.apply(session) }
        }
    }

    private var formattingBar: some View {
        HStack(spacing: 10) {
            Toggle("B", isOn: $engine.bold)
                .toggleStyle(.button)
                .fontWeight(.bold)
                .help("Bold for new paragraphs")
            ColorPicker("Text color", selection: $engine.selectedColor, supportsOpacity: false)
                .labelsHidden()
                .help("Text color for new paragraphs")
            Button("Paragraph", systemImage: "paragraphsign") { engine.appendParagraph() }
                .keyboardShortcut(.return, modifiers: [.command])
            Divider().frame(height: 22)
            Button("Table", systemImage: "tablecells") { engine.appendTable() }
            Button("Image", systemImage: "photo") { engine.chooseImage() }
            Spacer()
        }
        .buttonStyle(.bordered)
        .controlSize(.small)
        .padding(10)
    }
}

private struct TextEditSheet: View {
    @Environment(\.dismiss) private var dismiss
    @FocusState private var textFocused: Bool
    @State private var text: String
    @State private var failed = false
    let edit: DocumentTextEdit
    let apply: () -> Bool

    init(edit: DocumentTextEdit, apply: @escaping () -> Bool) {
        self.edit = edit
        self.apply = apply
        _text = State(initialValue: edit.text)
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Edit Table Cell")
                .font(.headline)
            TextEditor(text: $text)
                .focused($textFocused)
                .accessibilityLabel("Cell text")
                .border(.quaternary)
                .onChange(of: text) { _, value in failed = !edit.update(value) }
            if failed {
                Text("Couldn’t apply the text. Check the input and try again.")
                    .foregroundStyle(.red)
            }
            HStack {
                Spacer()
                Button("Cancel", role: .cancel) { dismiss() }
                Button("Apply") {
                    if edit.update(text) && apply() { dismiss() }
                    else { failed = true }
                }
                .keyboardShortcut(.return, modifiers: [.command])
            }
        }
        .padding(20)
        .frame(width: 480, height: 300)
        .onAppear { textFocused = true }
    }
}
