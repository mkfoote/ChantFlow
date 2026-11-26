import SwiftUI
import AppKit
import CWordCore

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
    nonisolated(unsafe) let document: OpaquePointer
    nonisolated(unsafe) private(set) var layout: OpaquePointer?
    @Published private(set) var revision = 0
    @Published var draft = "Write something beautiful…"
    @Published var bold = false
    @Published var selectedColor = Color(red: 0.12, green: 0.12, blue: 0.14)

    init() {
        guard let document = cw_document_create() else { fatalError("Unable to create document") }
        self.document = document
        buildWelcomeDocument()
        relayout()
    }

    deinit {
        if let layout { cw_layout_destroy(layout) }
        cw_document_destroy(document)
    }

    var pageCount: Int {
        _ = revision
        return layout.map { Int(cw_layout_page_count($0)) } ?? 0
    }

    var pageSetup: CWPageSetup {
        layout.map { cw_layout_page_setup($0) } ?? cw_page_setup_letter()
    }

    func itemCount(page: Int) -> Int {
        guard let layout else { return 0 }
        return Int(cw_layout_item_count(layout, page))
    }

    func item(page: Int, index: Int) -> CWLayoutItem? {
        guard let layout, let pointer = cw_layout_item(layout, page, index) else { return nil }
        return pointer.pointee
    }

    func appendDraft() {
        var style = cw_text_style_default()
        style.bold = bold ? 1 : 0
        style.font_size = 13
        style.foreground = colorComponents(selectedColor)
        let paragraph = cw_document_append_paragraph(document, CW_ALIGN_LEFT, 4, 12)
        guard paragraph != .max else { return }
        draft.withCString { text in
            _ = cw_paragraph_append_text(document, paragraph, text, style)
        }
        draft = ""
        relayout()
    }

    func appendTable() {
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
        let values = [
            ["Feature", "Shared engine implementation", "Status"],
            ["Text", "Rich UTF-8 style runs", "Ready"],
            ["Pages", "Automatic line and page breaks", "Ready"],
            ["Tables", "Weighted columns and repeated headers", "Ready"]
        ]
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
        appendTable()
    }

    private func relayout() {
        if let layout { cw_layout_destroy(layout) }
        layout = cw_document_layout(document)
        revision &+= 1
    }

    private func colorComponents(_ color: Color) -> CWColor {
        let converted = NSColor(color).usingColorSpace(.deviceRGB) ?? .textColor
        return CWColor(r: UInt8(converted.redComponent * 255),
                       g: UInt8(converted.greenComponent * 255),
                       b: UInt8(converted.blueComponent * 255), a: 255)
    }
}

struct EditorView: View {
    @StateObject private var engine = EditorEngine()

    var body: some View {
        VStack(spacing: 0) {
            formattingBar
            Divider()
            ScrollView([.vertical, .horizontal]) {
                LazyVStack(spacing: 28) {
                    ForEach(0..<engine.pageCount, id: \.self) { page in
                        PageCanvas(engine: engine, page: page)
                    }
                }
                .padding(36)
            }
            .background(Color(nsColor: .underPageBackgroundColor))
            Divider()
            HStack {
                Text("Page \(max(engine.pageCount, 1))")
                Spacer()
                Text("C engine • Letter • 72 pt/in")
            }
            .font(.caption)
            .foregroundStyle(.secondary)
            .padding(.horizontal, 14)
            .frame(height: 28)
        }
    }

    private var formattingBar: some View {
        HStack(spacing: 10) {
            TextField("Add a paragraph", text: $engine.draft)
                .textFieldStyle(.roundedBorder)
                .frame(minWidth: 260)
                .onSubmit { engine.appendDraft() }
            Toggle("B", isOn: $engine.bold)
                .toggleStyle(.button)
                .fontWeight(.bold)
            ColorPicker("Text color", selection: $engine.selectedColor, supportsOpacity: false)
                .labelsHidden()
            Button("Add Text") { engine.appendDraft() }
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

struct PageCanvas: View {
    @ObservedObject var engine: EditorEngine
    let page: Int

    var body: some View {
        let setup = engine.pageSetup
        Canvas { context, _ in
            for index in 0..<engine.itemCount(page: page) {
                guard let item = engine.item(page: page, index: index) else { continue }
                draw(item, in: &context)
            }
        }
        .frame(width: CGFloat(setup.width), height: CGFloat(setup.height))
        .background(.white)
        .shadow(color: .black.opacity(0.18), radius: 9, y: 4)
        .accessibilityLabel("Document page \(page + 1)")
    }

    private func draw(_ item: CWLayoutItem, in context: inout GraphicsContext) {
        let rect = CGRect(x: CGFloat(item.x), y: CGFloat(item.y),
                          width: CGFloat(item.width), height: CGFloat(item.height))
        switch item.type {
        case CW_ITEM_TEXT:
            drawText(item, rect: rect, in: &context)
        case CW_ITEM_TABLE_CELL:
            context.fill(Path(rect), with: .color(color(item.fill)))
            context.stroke(Path(rect), with: .color(.gray.opacity(0.55)), lineWidth: 0.7)
            drawText(item, rect: rect.insetBy(dx: 6, dy: 5), in: &context)
        case CW_ITEM_IMAGE:
            if let resource = item.resource.map({ String(cString: $0) }),
               let image = NSImage(contentsOfFile: resource) {
                context.draw(Image(nsImage: image), in: rect)
            } else {
                context.fill(Path(roundedRect: rect, cornerRadius: 6), with: .color(.blue.opacity(0.08)))
                context.stroke(Path(roundedRect: rect, cornerRadius: 6),
                               with: .color(.blue.opacity(0.35)), style: StrokeStyle(dash: [7, 5]))
                context.draw(Text("Image").font(.title3).foregroundStyle(.blue.opacity(0.65)),
                             at: CGPoint(x: rect.midX, y: rect.midY))
            }
        default:
            break
        }
    }

    private func drawText(_ item: CWLayoutItem, rect: CGRect, in context: inout GraphicsContext) {
        guard let pointer = item.text else { return }
        if item.style.background.a != 0 {
            context.fill(Path(rect), with: .color(color(item.style.background)))
        }
        let family = item.style.font_family.map { String(cString: $0) } ?? "Helvetica"
        var font = Font.custom(family, size: CGFloat(item.style.font_size))
        if item.style.bold != 0 { font = font.weight(.bold) }
        let text = Text(String(cString: pointer))
            .font(font)
            .italic(item.style.italic != 0)
            .underline(item.style.underline != 0)
            .foregroundStyle(color(item.style.foreground))
        context.draw(text, in: rect)
    }

    private func color(_ value: CWColor) -> Color {
        Color(red: Double(value.r) / 255, green: Double(value.g) / 255,
              blue: Double(value.b) / 255, opacity: Double(value.a) / 255)
    }
}
