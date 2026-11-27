import AppKit
import CWordCore
import SwiftUI

enum TextAlignmentChoice: String, CaseIterable {
    case left = "Left", center = "Center", right = "Right"

    init(_ core: CWAlignment) {
        switch core {
        case CW_ALIGN_CENTER: self = .center
        case CW_ALIGN_RIGHT: self = .right
        default: self = .left
        }
    }

    var core: CWAlignment {
        switch self {
        case .left: CW_ALIGN_LEFT
        case .center: CW_ALIGN_CENTER
        case .right: CW_ALIGN_RIGHT
        }
    }

    var symbol: String { "text.align\(rawValue.lowercased())" }
}

enum FormatChange {
    case font(String), size(Float), bold(Bool), italic(Bool), underline(Bool), strike(Bool)
    case foreground(Color), highlight(Color), alignment(TextAlignmentChoice)
}

struct InlineFormat: Equatable {
    var font: String
    var size: Float
    var bold: Bool
    var italic: Bool
    var underline: Bool
    var strike: Bool
    var foreground: Color
    var highlight: Color
    var alignment: TextAlignmentChoice
    var mixed: CWStyleFields

    init(_ style: CWTextStyle = cw_text_style_default(), alignment: CWAlignment = CW_ALIGN_LEFT,
         mixed: CWStyleFields = 0) {
        font = style.font_family.map { String(cString: $0) } ?? "sans-serif"
        size = style.font_size
        bold = style.bold != 0
        italic = style.italic != 0
        underline = style.underline != 0
        strike = style.strikethrough != 0
        foreground = Self.color(style.foreground)
        highlight = Self.color(style.background)
        self.alignment = TextAlignmentChoice(alignment)
        self.mixed = mixed
    }

    mutating func apply(_ change: FormatChange) -> CWStyleFields {
        let field: Int
        switch change {
        case .font(let value): font = value; field = CW_STYLE_FONT
        case .size(let value): size = value; field = CW_STYLE_SIZE
        case .bold(let value): bold = value; field = CW_STYLE_BOLD
        case .italic(let value): italic = value; field = CW_STYLE_ITALIC
        case .underline(let value): underline = value; field = CW_STYLE_UNDERLINE
        case .strike(let value): strike = value; field = CW_STYLE_STRIKE
        case .foreground(let value): foreground = value; field = CW_STYLE_FOREGROUND
        case .highlight(let value): highlight = value; field = CW_STYLE_BACKGROUND
        case .alignment(let value): alignment = value; return 0
        }
        mixed &= ~CWStyleFields(field)
        return CWStyleFields(field)
    }

    func withStyle<T>(_ body: (CWTextStyle) -> T) -> T {
        font.withCString { family in
            var style = cw_text_style_default()
            style.font_family = family
            style.font_size = size
            style.bold = bold ? 1 : 0
            style.italic = italic ? 1 : 0
            style.underline = underline ? 1 : 0
            style.strikethrough = strike ? 1 : 0
            style.foreground = Self.components(foreground)
            style.background = Self.components(highlight)
            return body(style)
        }
    }

    private static func color(_ color: CWColor) -> Color {
        Color(.sRGB, red: Double(color.r) / 255, green: Double(color.g) / 255,
              blue: Double(color.b) / 255, opacity: Double(color.a) / 255)
    }

    private static func components(_ color: Color) -> CWColor {
        let rgb = NSColor(color).usingColorSpace(.sRGB) ?? .black
        func byte(_ value: CGFloat) -> UInt8 { UInt8((min(1, max(0, value)) * 255).rounded()) }
        return CWColor(r: byte(rgb.redComponent), g: byte(rgb.greenComponent),
                       b: byte(rgb.blueComponent), a: byte(rgb.alphaComponent))
    }
}

struct CharacterFormatBar: View {
    let format: InlineFormat
    let apply: (FormatChange) -> Void

    private let families = [
        ("System", "sans-serif"), ("Serif", "serif"), ("Monospace", "monospace"),
        ("Georgia", "Georgia"), ("Helvetica", "Helvetica"), ("Menlo", "Menlo")
    ]
    private let sizes: [Float] = [8, 9, 10, 11, 12, 13, 14, 16, 18, 20, 24, 28, 30, 36, 48, 60, 72, 96]
    private let highlights: [(String, Color)] = [
        ("Yellow", Color(red: 1, green: 0.90, blue: 0.40)),
        ("Green", Color(red: 0.71, green: 0.92, blue: 0.61)),
        ("Blue", Color(red: 0.62, green: 0.86, blue: 1)),
        ("Pink", Color(red: 1, green: 0.75, blue: 0.83))
    ]

    var body: some View {
        HStack(spacing: 6) {
            Menu {
                ForEach(families, id: \.1) { name, family in
                    choice(name, selected: !mixed(CW_STYLE_FONT) && format.font == family) { apply(.font(family)) }
                }
                Menu("More Fonts") {
                    ForEach(NSFontManager.shared.availableFontFamilies, id: \.self) { family in
                        choice(family, selected: !mixed(CW_STYLE_FONT) && format.font == family) { apply(.font(family)) }
                    }
                }
            } label: {
                Text(mixed(CW_STYLE_FONT) ? "Font" : (families.first { $0.1 == format.font }?.0 ?? format.font))
                    .lineLimit(1)
                    .frame(maxWidth: 105)
            }
            .help("Font family")
            .accessibilityLabel("Font family")

            Menu {
                ForEach(sizes, id: \.self) { size in
                    choice(size.formatted(), selected: !mixed(CW_STYLE_SIZE) && format.size == size) {
                        apply(.size(size))
                    }
                }
            } label: {
                Text(mixed(CW_STYLE_SIZE) ? "Size" : format.size.formatted())
            }
            .help("Font size")
            .accessibilityLabel("Font size")

            trait("Bold", symbol: "bold", active: format.bold && !mixed(CW_STYLE_BOLD)) { apply(.bold($0)) }
                .keyboardShortcut("b", modifiers: .command)
            trait("Italic", symbol: "italic", active: format.italic && !mixed(CW_STYLE_ITALIC)) { apply(.italic($0)) }
                .keyboardShortcut("i", modifiers: .command)
            trait("Underline", symbol: "underline", active: format.underline && !mixed(CW_STYLE_UNDERLINE)) { apply(.underline($0)) }
                .keyboardShortcut("u", modifiers: .command)
            trait("Strikethrough", symbol: "strikethrough", active: format.strike && !mixed(CW_STYLE_STRIKE)) { apply(.strike($0)) }

            ColorPicker("Text color", selection: Binding(get: { format.foreground }, set: { apply(.foreground($0)) }),
                        supportsOpacity: false)
                .labelsHidden()
                .help("Text color")

            Menu {
                ForEach(highlights, id: \.0) { name, color in
                    Button { apply(.highlight(color)) } label: { Label(name, systemImage: "circle.fill").tint(color) }
                }
                Divider()
                Button("Remove Highlight") { apply(.highlight(.clear)) }
            } label: { Image(systemName: "highlighter") }
                .help("Highlight color")
                .accessibilityLabel("Highlight color")

            Menu {
                ForEach(TextAlignmentChoice.allCases, id: \.self) { alignment in
                    choice(alignment.rawValue, selected: format.alignment == alignment) { apply(.alignment(alignment)) }
                }
            } label: { Image(systemName: format.alignment.symbol) }
                .help("Text alignment")
                .accessibilityLabel("Text alignment")
        }
    }

    private func mixed(_ field: Int) -> Bool { format.mixed & CWStyleFields(field) != 0 }

    private func trait(_ name: String, symbol: String, active: Bool, change: @escaping (Bool) -> Void) -> some View {
        Button { change(!active) } label: {
            Image(systemName: symbol).foregroundStyle(active ? Color.accentColor : Color.primary)
        }
        .help(name)
        .accessibilityLabel(name)
        .accessibilityAddTraits(active ? .isSelected : [])
    }

    private func choice(_ title: String, selected: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            if selected { Label(title, systemImage: "checkmark") }
            else { Text(title) }
        }
    }
}
