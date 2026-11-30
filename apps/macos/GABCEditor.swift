import AppKit
import SwiftUI
import UniformTypeIdentifiers
import WebKit

private let defaultGABC = """
name: Kyrie;
centering-scheme: latin;
%%
(c4) Ky(f)ri(g)e(h) e(g)lé(f)i(g)son.(f.) (::)
"""

struct GABCImageMetadata: Codable, Equatable {
    let type: String
    let version: Int
    let source: String

    init(source: String) {
        type = "gabc"
        version = 1
        self.source = source
    }

    static func source(from value: String) -> String? {
        guard let data = value.data(using: .utf8),
              let metadata = try? JSONDecoder().decode(Self.self, from: data),
              metadata.type == "gabc" else { return nil }
        return metadata.source
    }

    var encoded: String? {
        guard let data = try? JSONEncoder().encode(self) else { return nil }
        return String(data: data, encoding: .utf8)
    }
}

@MainActor
final class GABCEditorModel: ObservableObject {
    @Published var source: String
    @Published var widthInches = 4.5
    @Published private(set) var status = "Rendering preview…"
    @Published private(set) var previewIsValid = false
    @Published private(set) var isSaving = false

    let editingBlock: UInt32?
    weak var renderer: GABCPreview.Coordinator?
    var commit: ((Data, String, UInt32?) -> Bool)?
    var close: (() -> Void)?

    init(source: String, editingBlock: UInt32?) {
        self.source = source
        self.editingBlock = editingBlock
    }

    func previewFinished(error: String?) {
        if let error {
            previewIsValid = false
            status = error
        } else {
            previewIsValid = true
            status = "Preview is up to date"
        }
    }

    func saveToDocument() {
        guard !source.utf8.contains(0), let renderer, previewIsValid else { return }
        isSaving = true
        status = "Creating PNG…"
        renderer.exportPNG { [weak self] result in
            guard let self else { return }
            self.isSaving = false
            switch result {
            case .success(let data):
                if self.commit?(data, self.source, self.editingBlock) == true {
                    self.close?()
                } else {
                    self.status = "The chant couldn’t be added to the document."
                }
            case .failure(let error):
                self.status = error.localizedDescription
            }
        }
    }

    func openGABC() {
        let panel = NSOpenPanel()
        panel.title = "Open GABC"
        panel.allowedContentTypes = [UTType(filenameExtension: "gabc") ?? .plainText]
        panel.allowsMultipleSelection = false
        guard panel.runModal() == .OK, let url = panel.url,
              let text = try? String(contentsOf: url, encoding: .utf8) else { return }
        source = text
    }

    func saveGABC() {
        let panel = NSSavePanel()
        panel.title = "Save GABC"
        panel.allowedContentTypes = [UTType(filenameExtension: "gabc") ?? .plainText]
        panel.nameFieldStringValue = "chant.gabc"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        do {
            try source.write(to: url, atomically: true, encoding: .utf8)
            status = "Saved \(url.lastPathComponent)"
        } catch {
            status = "The GABC file couldn’t be saved."
        }
    }
}

struct GABCEditorView: View {
    @ObservedObject var model: GABCEditorModel

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                Button("Open…", systemImage: "folder") { model.openGABC() }
                Button("Save GABC…", systemImage: "square.and.arrow.down") { model.saveGABC() }
                Divider().frame(height: 22)
                Picker("Score width", selection: $model.widthInches) {
                    Text("4 in").tag(4.0)
                    Text("4.5 in").tag(4.5)
                    Text("5 in").tag(5.0)
                    Text("6 in").tag(6.0)
                }
                .frame(width: 165)
                Spacer()
                Button(model.editingBlock == nil ? "Insert in Document" : "Update Document",
                       systemImage: "doc.badge.plus") {
                    model.saveToDocument()
                }
                .buttonStyle(.borderedProminent)
                .disabled(!model.previewIsValid || model.isSaving)
            }
            .buttonStyle(.bordered)
            .controlSize(.small)
            .padding(10)

            Divider()
            HSplitView {
                VStack(alignment: .leading, spacing: 6) {
                    Text("GABC SOURCE").font(.caption).foregroundStyle(.secondary)
                    TextEditor(text: $model.source)
                        .font(.system(size: 13, design: .monospaced))
                        .scrollContentBackground(.hidden)
                        .padding(6)
                        .background(Color(nsColor: .textBackgroundColor))
                        .overlay(RoundedRectangle(cornerRadius: 5).stroke(.separator))
                }
                .padding(12)
                .frame(minWidth: 350, idealWidth: 470)

                VStack(alignment: .leading, spacing: 6) {
                    Text("CHANT PREVIEW").font(.caption).foregroundStyle(.secondary)
                    GABCPreview(model: model)
                        .background(Color.white)
                        .overlay(RoundedRectangle(cornerRadius: 5).stroke(.separator))
                }
                .padding(12)
                .frame(minWidth: 390)
            }

            Divider()
            HStack {
                Image(systemName: model.previewIsValid ? "checkmark.circle" : "exclamationmark.triangle")
                Text(model.status).lineLimit(1)
                Spacer()
                Text("Rendered locally with Exsurge from Gregorio GABC")
            }
            .font(.caption)
            .foregroundStyle(.secondary)
            .padding(.horizontal, 12)
            .frame(height: 28)
        }
    }
}

struct GABCPreview: NSViewRepresentable {
    @ObservedObject var model: GABCEditorModel

    func makeCoordinator() -> Coordinator { Coordinator(model: model) }

    func makeNSView(context: Context) -> WKWebView {
        let configuration = WKWebViewConfiguration()
        configuration.userContentController.add(context.coordinator, name: "preview")
        let view = WKWebView(frame: .zero, configuration: configuration)
        view.navigationDelegate = context.coordinator
        view.setValue(false, forKey: "drawsBackground")
        context.coordinator.webView = view
        model.renderer = context.coordinator
        let previewURL = Bundle.main.url(forResource: "GABCPreview", withExtension: "html")
            ?? Bundle.module.url(forResource: "GABCPreview", withExtension: "html")
        if let html = previewURL {
            view.loadFileURL(html, allowingReadAccessTo: html.deletingLastPathComponent())
        } else {
            model.previewFinished(error: "The GABC renderer is missing.")
        }
        return view
    }

    func updateNSView(_ view: WKWebView, context: Context) {
        context.coordinator.update(source: model.source, width: model.widthInches)
    }

    static func dismantleNSView(_ view: WKWebView, coordinator: Coordinator) {
        view.configuration.userContentController.removeScriptMessageHandler(forName: "preview")
        view.navigationDelegate = nil
    }

    @MainActor
    final class Coordinator: NSObject, WKScriptMessageHandler, WKNavigationDelegate {
        weak var model: GABCEditorModel?
        weak var webView: WKWebView?
        private var isReady = false
        private var pending: (String, Double)?
        private var lastSource = ""
        private var lastWidth = 0.0

        init(model: GABCEditorModel) { self.model = model }

        func update(source: String, width: Double) {
            guard source != lastSource || width != lastWidth else { return }
            lastSource = source
            lastWidth = width
            pending = (source, width)
            renderPending()
        }

        func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
            isReady = true
            renderPending()
        }

        private func renderPending() {
            guard isReady, let webView, let (source, width) = pending else { return }
            pending = nil
            model?.previewFinished(error: "Rendering preview…")
            guard let data = try? JSONEncoder().encode(source),
                  let json = String(data: data, encoding: .utf8) else { return }
            webView.evaluateJavaScript("renderGabc(\(json), \(width * 96.0))")
        }

        func userContentController(_ userContentController: WKUserContentController,
                                   didReceive message: WKScriptMessage) {
            guard let values = message.body as? [String: Any] else { return }
            if values["ok"] as? Bool == true {
                model?.previewFinished(error: nil)
            } else {
                let error = values["error"] as? String ?? "The GABC could not be rendered."
                model?.previewFinished(error: error)
            }
        }

        func exportPNG(completion: @escaping (Result<Data, Error>) -> Void) {
            guard let webView else {
                completion(.failure(GABCPreviewError.rendererUnavailable))
                return
            }
            Task {
                do {
                    let value = try await webView.callAsyncJavaScript(
                        "return await exportPNG();", arguments: [:], in: nil, contentWorld: .page)
                    guard let url = value as? String,
                          let comma = url.firstIndex(of: ","),
                          let data = Data(base64Encoded: String(url[url.index(after: comma)...])) else {
                        completion(.failure(GABCPreviewError.invalidPNG))
                        return
                    }
                    completion(.success(data))
                } catch {
                    completion(.failure(error))
                }
            }
        }
    }
}

private enum GABCPreviewError: LocalizedError {
    case rendererUnavailable, invalidPNG

    var errorDescription: String? {
        switch self {
        case .rendererUnavailable: "The GABC renderer is unavailable."
        case .invalidPNG: "The rendered chant could not be converted to PNG."
        }
    }
}

@MainActor
final class GABCEditorWindowController: NSWindowController, NSWindowDelegate {
    private let key: ObjectIdentifier
    private let model: GABCEditorModel

    init(engine: EditorEngine, image: PageImage?) {
        key = ObjectIdentifier(engine)
        let source = image.flatMap { GABCImageMetadata.source(from: $0.metadata) } ?? defaultGABC
        model = GABCEditorModel(source: source, editingBlock: image?.id)
        let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1040, height: 720),
                              styleMask: [.titled, .closable, .miniaturizable, .resizable],
                              backing: .buffered, defer: false)
        window.title = image == nil ? "New GABC Chant" : "Edit GABC Chant"
        window.minSize = NSSize(width: 800, height: 520)
        window.contentViewController = NSHostingController(rootView: GABCEditorView(model: model))
        super.init(window: window)
        window.delegate = self
        window.center()
        model.commit = { [weak engine] data, source, block in
            engine?.saveGABCImage(png: data, source: source, replacing: block) == true
        }
        model.close = { [weak window] in window?.close() }
    }

    required init?(coder: NSCoder) { nil }

    func windowWillClose(_ notification: Notification) {
        GABCEditorWindows.closed(key)
    }
}

@MainActor
enum GABCEditorWindows {
    private static var openWindows: [ObjectIdentifier: GABCEditorWindowController] = [:]

    static func open(for engine: EditorEngine, image: PageImage?) {
        let key = ObjectIdentifier(engine)
        if let existing = openWindows[key] {
            existing.window?.makeKeyAndOrderFront(nil)
            return
        }
        let controller = GABCEditorWindowController(engine: engine, image: image)
        openWindows[key] = controller
        controller.showWindow(nil)
        controller.window?.makeKeyAndOrderFront(nil)
    }

    static func closed(_ key: ObjectIdentifier) {
        openWindows.removeValue(forKey: key)
    }
}
