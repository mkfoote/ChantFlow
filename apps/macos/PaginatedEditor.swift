import AppKit
import CoreText
import CWordCore
import SwiftUI
import UniformTypeIdentifiers

struct PaginatedEditor: NSViewRepresentable {
    @ObservedObject var engine: EditorEngine

    func makeNSView(context: Context) -> EditorScrollView {
        let scroll = EditorScrollView()
        scroll.hasVerticalScroller = true
        scroll.hasHorizontalScroller = true
        scroll.backgroundColor = .underPageBackgroundColor
        let editor = InlinePageView(engine: engine)
        scroll.documentView = editor
        engine.editor = editor
        return scroll
    }

    func updateNSView(_ scroll: EditorScrollView, context: Context) {
        guard let editor = scroll.documentView as? InlinePageView else { return }
        editor.refresh()
        editor.focusRequestedParagraph()
    }
}

final class EditorScrollView: NSScrollView {
    override func tile() {
        super.tile()
        (documentView as? InlinePageView)?.resizeToViewport()
    }
}

private func nativeColor(_ color: CWColor) -> NSColor {
    NSColor(srgbRed: CGFloat(color.r) / 255, green: CGFloat(color.g) / 255,
            blue: CGFloat(color.b) / 255, alpha: CGFloat(color.a) / 255)
}

private func styledText(_ text: String, _ style: CWTextStyle) -> NSAttributedString {
    let color = nativeColor(style.foreground)
    return NSAttributedString(string: text, attributes: [
        NSAttributedString.Key(kCTFontAttributeName as String): documentFont(style),
        NSAttributedString.Key(kCTForegroundColorAttributeName as String): color.cgColor,
        .foregroundColor: color
    ])
}

/// AppKit speaks UTF-16 while the C engine addresses UTF-8 byte ranges.
private func byteOffset(_ offset: Int, in text: String) -> Int? {
    guard offset >= 0, let index = text.utf16.index(text.utf16.startIndex, offsetBy: offset,
                                                  limitedBy: text.utf16.endIndex),
          let byte = index.samePosition(in: text.utf8) else { return nil }
    return text.utf8.distance(from: text.utf8.startIndex, to: byte)
}

private func utf16Offset(_ byte: Int, in text: String) -> Int? {
    guard byte >= 0, let index = text.utf8.index(text.utf8.startIndex, offsetBy: byte,
                                                limitedBy: text.utf8.endIndex),
          let unit = index.samePosition(in: text.utf16) else { return nil }
    return text.utf16.distance(from: text.utf16.startIndex, to: unit)
}

private struct TextFragment {
    let rect: CGRect
    let text: String
    let bytes: Range<Int>
    let shape: CTLine
    let ascent: CGFloat
    let foreground: CGColor
    let background: NSColor?
    let underline: Bool
    let strike: Bool
    let caretOnly: Bool

    init(_ item: CWLayoutItem) {
        self.init(rect: item.rect, text: item.text.map { String(cString: $0) } ?? "",
                  offset: item.text_offset, style: item.style, caretOnly: item.text_caret_only != 0)
    }

    init(rect: CGRect, text: String, offset: Int, style: CWTextStyle, caretOnly: Bool = false) {
        self.caretOnly = caretOnly
        self.rect = rect
        self.text = text
        bytes = offset..<(offset + text.utf8.count)
        shape = CTLineCreateWithAttributedString(styledText(text, style))
        var ascent: CGFloat = 0
        CTLineGetTypographicBounds(shape, &ascent, nil, nil)
        self.ascent = ascent
        foreground = nativeColor(style.foreground).cgColor
        background = style.background.a == 0 ? nil : nativeColor(style.background)
        underline = style.underline != 0
        strike = style.strikethrough != 0
    }

    func byte(at x: CGFloat) -> Int {
        if x <= rect.minX || text.isEmpty { return bytes.lowerBound }
        if x >= rect.maxX { return bytes.upperBound }
        let index = CTLineGetStringIndexForPosition(shape, CGPoint(x: x - rect.minX, y: 0))
        return bytes.lowerBound + (byteOffset(index, in: text) ?? 0)
    }

    func x(at byte: Int) -> CGFloat {
        guard let index = utf16Offset(byte - bytes.lowerBound, in: text) else { return rect.minX }
        let offset = CTLineGetOffsetForStringIndex(shape, index, nil)
        return rect.minX + min(max(0, offset), rect.width)
    }
}

private extension CWLayoutItem {
    var rect: CGRect { CGRect(x: CGFloat(x), y: CGFloat(y), width: CGFloat(width), height: CGFloat(height)) }
}

private struct VisualLine {
    let target: EditorTextTarget
    let page: Int
    var rect: CGRect
    var fragments: [TextFragment]

    var start: Int { fragments.first?.bytes.lowerBound ?? 0 }
    var end: Int { fragments.last?.bytes.upperBound ?? 0 }
    var baseline: CGFloat { rect.minY + (fragments.map(\.ascent).max() ?? 0) }

    func byte(at x: CGFloat) -> Int {
        fragments.first { x < $0.rect.maxX }?.byte(at: x) ?? end
    }

    func caret(at byte: Int) -> CGRect {
        let inlineAnchor = fragments.last { $0.caretOnly && $0.bytes.lowerBound == byte }
        let fragment = inlineAnchor ?? fragments.first { byte <= $0.bytes.upperBound } ?? fragments.last
        return CGRect(x: fragment?.x(at: byte) ?? rect.minX, y: rect.minY, width: 1.5, height: rect.height)
    }
}

private struct VisualCell {
    let rect: CGRect
    let fill: NSColor
    let lines: Range<Int>
}

private enum ImageCorner: CaseIterable {
    case topLeft, topRight, bottomLeft, bottomRight

    var dx: CGFloat { self == .topLeft || self == .bottomLeft ? -1 : 1 }
    var dy: CGFloat { self == .topLeft || self == .topRight ? -1 : 1 }

    func point(in rect: CGRect) -> CGPoint {
        CGPoint(x: rect.midX + dx * rect.width / 2, y: rect.midY + dy * rect.height / 2)
    }
}

private func rotatePoint(_ point: CGPoint, around center: CGPoint, by angle: CGFloat) -> CGPoint {
    let dx = point.x - center.x, dy = point.y - center.y
    return CGPoint(x: center.x + dx * cos(angle) - dy * sin(angle),
                   y: center.y + dx * sin(angle) + dy * cos(angle))
}

private struct ImageGesture {
    let image: PageImage
    let frame: CGRect
    let start: CGPoint
    let corner: ImageCorner?
    var preview: CGRect?

    mutating func update(to point: CGPoint, toggleAspectLock: Bool) {
        let dx = point.x - start.x, dy = point.y - start.y
        if preview == nil && hypot(dx, dy) < 3 { return }
        guard let corner else {
            preview = frame.offsetBy(dx: dx, dy: dy)
            return
        }
        let center = CGPoint(x: frame.midX, y: frame.midY)
        let local = rotatePoint(CGPoint(x: center.x + dx, y: center.y + dy), around: center, by: -image.radians)
        var width = max(12, frame.width + corner.dx * (local.x - center.x))
        var height = max(12, frame.height + corner.dy * (local.y - center.y))
        if (image.options.lock_aspect != 0) != toggleAspectLock {
            let xScale = width / frame.width, yScale = height / frame.height
            let scale = max(12 / min(frame.width, frame.height),
                            abs(xScale - 1) > abs(yScale - 1) ? xScale : yScale)
            width = frame.width * scale
            height = frame.height * scale
        }
        let adjustedCenter = CGPoint(x: center.x + corner.dx * (width - frame.width) / 2,
                                     y: center.y + corner.dy * (height - frame.height) / 2)
        let rotatedCenter = rotatePoint(adjustedCenter, around: center, by: image.radians)
        preview = CGRect(x: rotatedCenter.x - width / 2, y: rotatedCenter.y - height / 2,
                         width: width, height: height)
    }
}

final class InlinePageView: NSView, @preconcurrency NSTextInputClient {
    private let engine: EditorEngine
    private var renderedRevision = -1
    private var lines: [VisualLine] = []
    private var pageLines: [Range<Int>] = []
    private var pageCells: [[VisualCell]] = []
    private var pageImages: [[PageImage]] = []
    private var imageGesture: ImageGesture?
    private var dropPage: Int?
    private var pointerTracking: NSTrackingArea?
    private var targetLines: [EditorTextTarget: [Int]] = [:]
    private var textOrder: [EditorTextTarget] = []
    private let padding: CGFloat = 36
    private let gap: CGFloat = 28
    private var handledRequest: UInt32?

    private var activeTarget: EditorTextTarget?
    private var committedText = ""
    private var anchor = 0
    private var head = 0
    private var preferredLine: Int?
    private var preferredPage: Int?
    private var verticalX: CGFloat?
    private var draggingSelection = false
    private var pendingFormat: (value: InlineFormat, fields: CWStyleFields)?
    private var formatRefreshScheduled = false
    private struct Composition {
        let baseRange: NSRange
        let text: String
        let previousAnchor: Int
        let previousHead: Int
        var range: NSRange { NSRange(location: baseRange.location, length: text.utf16.count) }
    }
    private var composition: Composition?
    private let insertionIndicator = NSTextInsertionIndicator()

    init(engine: EditorEngine) {
        self.engine = engine
        super.init(frame: .zero)
        insertionIndicator.displayMode = .hidden
        insertionIndicator.color = NSColor(srgbRed: 0.1, green: 0.2, blue: 0.36, alpha: 1)
        addSubview(insertionIndicator)
        setAccessibilityElement(true)
        setAccessibilityRole(.textArea)
        setAccessibilityLabel("Document editor")
        registerForDraggedTypes([.fileURL, .png, .tiff])
    }

    required init?(coder: NSCoder) { nil }
    override var isFlipped: Bool { true }
    override var acceptsFirstResponder: Bool { true }
    override func accessibilityValue() -> Any? {
        if let image = engine.selectedImage { return image.description.isEmpty ? "Image" : image.description }
        return activeTarget == nil ? nil : visibleText
    }
    override func accessibilitySelectedText() -> String? {
        (visibleText as NSString).substring(with: selectedRange())
    }
    override func accessibilitySelectedTextRange() -> NSRange { selectedRange() }

    override func accessibilityChildren() -> [Any]? {
        guard let window else { return nil }
        let images: [PageImage] = pageImages.flatMap { $0 }
        var children: [Any] = []
        for image in images {
            let rect = rectOnDocument(image.bounds, page: image.page)
            guard rect.intersects(visibleRect) else { continue }
            let screen = window.convertToScreen(convert(rect, to: nil))
            let element = NSAccessibilityElement()
            element.setAccessibilityRole(.image)
            element.setAccessibilityFrame(screen)
            element.setAccessibilityLabel(image.description.isEmpty ? "Image" : image.description)
            element.setAccessibilityParent(self)
            children.append(element)
        }
        return children
    }

    override func becomeFirstResponder() -> Bool {
        updateCaret(focused: true)
        return super.becomeFirstResponder()
    }

    override func resignFirstResponder() -> Bool {
        unmarkText()
        updateCaret(focused: false)
        return super.resignFirstResponder()
    }

    func resizeToViewport() {
        let page = engine.pageSetup
        let width = max(CGFloat(page.width) + 2 * padding, enclosingScrollView?.contentSize.width ?? 0)
        let count = engine.pageCount
        let height = CGFloat(count) * CGFloat(page.height) + CGFloat(max(0, count - 1)) * gap + 2 * padding
        let size = CGSize(width: width, height: height)
        if frame.size != size {
            setFrameSize(size)
            updateCaret()
        }
    }

    func refresh() {
        guard renderedRevision != engine.revision else { return }
        renderedRevision = engine.revision
        lines.removeAll(keepingCapacity: true)
        pageLines.removeAll(keepingCapacity: true)
        pageCells.removeAll(keepingCapacity: true)
        pageImages.removeAll(keepingCapacity: true)
        targetLines.removeAll(keepingCapacity: true)
        textOrder.removeAll(keepingCapacity: true)
        for page in 0..<engine.pageCount {
            let start = lines.count
            var cells: [VisualCell] = []
            var images: [PageImage] = []
            for index in 0..<engine.itemCount(page: page) {
                guard let item = engine.item(page: page, index: index) else { continue }
                if item.type == CW_ITEM_IMAGE {
                    images.append(PageImage(item, page: page))
                    continue
                }
                if item.type == CW_ITEM_TABLE_CELL {
                    let first = lines.count
                    addCellLines(item, page: page)
                    cells.append(VisualCell(rect: item.rect, fill: nativeColor(item.fill),
                                            lines: first..<lines.count))
                    continue
                }
                guard item.type == CW_ITEM_TEXT else { continue }
                let target = EditorTextTarget.paragraph(item.block_index)
                let fragment = TextFragment(item)
                if lines.count > start, lines[lines.count - 1].target == target,
                   lines[lines.count - 1].rect.minY == fragment.rect.minY {
                    lines[lines.count - 1].rect = lines[lines.count - 1].rect.union(fragment.rect)
                    lines[lines.count - 1].fragments.append(fragment)
                } else {
                    addLine(target, page: page, fragment: fragment)
                }
            }
            pageLines.append(start..<lines.count)
            pageCells.append(cells)
            pageImages.append(images.sorted {
                $0.options.layer == $1.options.layer ? $0.id < $1.id : $0.options.layer < $1.options.layer
            })
        }
        resizeToViewport()
        updateCaret()
    }

    private func addLine(_ target: EditorTextTarget, page: Int, fragment: TextFragment) {
        addLine(VisualLine(target: target, page: page, rect: fragment.rect, fragments: [fragment]))
    }

    private func addLine(_ line: VisualLine) {
        let target = line.target
        if targetLines[target] == nil { textOrder.append(target) }
        targetLines[target, default: []].append(lines.count)
        lines.append(line)
    }

    private func addCellLines(_ item: CWLayoutItem, page: Int) {
        let target = EditorTextTarget.cell(table: item.block_index, row: item.row, column: item.column)
        let x = item.rect.minX + CGFloat(CW_CELL_PADDING_X)
        let y = item.rect.minY + CGFloat(CW_CELL_PADDING_Y)
        let height = CGFloat(item.cell_line_height)
        guard let spans = item.cell_lines, let text = item.text else {
            // A short cell still has an insertion point in a continued row.
            let rect = CGRect(x: x, y: y, width: 0, height: height)
            addLine(target, page: page,
                    fragment: TextFragment(rect: rect, text: "", offset: item.text_offset, style: item.style))
            return
        }
        for index in 0..<item.cell_line_count {
            let span = spans[index]
            let rect = CGRect(x: x + CGFloat(span.x), y: y + CGFloat(index) * height,
                              width: CGFloat(span.width), height: height)
            guard let runs = span.runs else {
                addLine(target, page: page, fragment: TextFragment(
                    rect: rect, text: "", offset: span.offset, style: item.style))
                continue
            }
            let fragments = (0..<span.run_count).map { runIndex in
                let run = runs[runIndex]
                let bytes = UnsafeRawBufferPointer(start: text.advanced(by: run.offset - item.text_offset),
                                                   count: run.length)
                let runRect = CGRect(x: rect.minX + CGFloat(run.x), y: rect.minY,
                                     width: CGFloat(run.width), height: height)
                return TextFragment(rect: runRect, text: String(decoding: bytes, as: UTF8.self),
                                    offset: run.offset, style: run.style)
            }
            addLine(VisualLine(target: target, page: page, rect: rect, fragments: fragments))
        }
    }

    func focusRequestedParagraph() {
        guard let request = engine.requestedParagraph, request != handledRequest else { return }
        handledRequest = request
        activate(.paragraph(request), atByte: 0, line: nil, extending: false)
    }

    private func pageRect(_ page: Int) -> CGRect {
        let setup = engine.pageSetup
        return CGRect(x: ((bounds.width - CGFloat(setup.width)) / 2).rounded(.down),
                      y: padding + CGFloat(page) * (CGFloat(setup.height) + gap),
                      width: CGFloat(setup.width), height: CGFloat(setup.height))
    }

    private func rectOnDocument(_ rect: CGRect, page: Int) -> CGRect {
        let origin = pageRect(page).origin
        return rect.offsetBy(dx: origin.x, dy: origin.y)
    }

    override func draw(_ dirtyRect: NSRect) {
        super.draw(dirtyRect)
        guard let context = NSGraphicsContext.current?.cgContext else { return }
        let selection = bytes(for: selectedRange(), in: visibleText)
        let marked = composition.flatMap { bytes(for: $0.range, in: visibleText) }
        let stride = CGFloat(engine.pageSetup.height) + gap
        let firstPage = max(0, Int((dirtyRect.minY - padding - 4) / stride))
        let endPage = min(pageLines.count, Int((dirtyRect.maxY - padding) / stride) + 1)
        guard firstPage < endPage else { return }
        for page in firstPage..<endPage {
            let paper = pageRect(page)
            NSColor.black.withAlphaComponent(0.15).setFill()
            paper.offsetBy(dx: 0, dy: 4).fill()
            NSColor.white.setFill()
            paper.fill()
            context.saveGState()
            context.clip(to: paper)
            context.translateBy(x: paper.minX, y: paper.minY)
            drawImages(on: page, behind: true, context: context)
            for cell in pageCells[page] {
                cell.fill.setFill()
                cell.rect.fill()
                NSColor.gray.withAlphaComponent(0.55).setStroke()
                NSBezierPath(rect: cell.rect).stroke()
            }
            for index in pageLines[page] {
                let line = lines[index]
                let baseline = line.baseline
                for fragment in line.fragments {
                    fragment.background?.setFill()
                    if fragment.background != nil { fragment.rect.fill() }
                    if line.target == activeTarget {
                        if let selection, let rect = span(selection, in: fragment) {
                            NSColor.selectedContentBackgroundColor.withAlphaComponent(0.30).setFill()
                            rect.fill()
                        }
                        if let marked, let rect = span(marked, in: fragment) {
                            NSColor.controlAccentColor.setFill()
                            CGRect(x: rect.minX, y: rect.maxY - 1, width: rect.width, height: 1).fill()
                        }
                    }
                    let showEmptyMarker = if case .paragraph = line.target { true } else { false }
                    draw(fragment, baseline: baseline, in: context, showEmptyMarker: showEmptyMarker)
                }
            }
            drawImages(on: page, behind: false, context: context)
            if let selected = engine.selectedImage, selected.page == page, imageGesture?.preview == nil {
                drawSelection(selected.frame, angle: selected.radians, context: context)
            }
            if dropPage == page {
                context.setStrokeColor(NSColor.controlAccentColor.cgColor)
                context.setLineWidth(3)
                context.stroke(CGRect(origin: .zero, size: paper.size).insetBy(dx: 2, dy: 2))
            }
            context.restoreGState()
        }
        if let gesture = imageGesture, let preview = gesture.preview {
            drawImage(gesture.image, frame: preview, alpha: 0.8, context: context)
            drawSelection(preview, angle: gesture.image.radians, context: context)
        }
    }

    private func span(_ bytes: Range<Int>, in fragment: TextFragment) -> CGRect? {
        let intersection = bytes.clamped(to: fragment.bytes)
        guard !intersection.isEmpty else { return nil }
        let start = fragment.x(at: intersection.lowerBound)
        let end = fragment.x(at: intersection.upperBound)
        return CGRect(x: min(start, end), y: fragment.rect.minY,
                      width: max(1, abs(end - start)), height: fragment.rect.height)
    }

    private func draw(_ fragment: TextFragment, baseline: CGFloat, in context: CGContext,
                      showEmptyMarker: Bool) {
        guard !fragment.text.isEmpty else {
            guard showEmptyMarker && !fragment.caretOnly else { return }
            ("¶" as NSString).draw(at: fragment.rect.origin,
                                   withAttributes: [.foregroundColor: NSColor.gray,
                                                    .font: NSFont.systemFont(ofSize: 12)])
            return
        }
        context.saveGState()
        context.translateBy(x: fragment.rect.minX, y: baseline)
        context.scaleBy(x: 1, y: -1)
        context.textMatrix = .identity
        context.textPosition = .zero
        CTLineDraw(fragment.shape, context)
        context.restoreGState()
        if fragment.underline || fragment.strike {
            context.saveGState()
            context.setFillColor(fragment.foreground)
            let thickness = max(0.75, fragment.ascent / 16)
            if fragment.underline {
                context.fill(CGRect(x: fragment.rect.minX, y: baseline + thickness,
                                    width: fragment.rect.width, height: thickness))
            }
            if fragment.strike {
                context.fill(CGRect(x: fragment.rect.minX, y: baseline - fragment.ascent * 0.30,
                                    width: fragment.rect.width, height: thickness))
            }
            context.restoreGState()
        }
    }

    private func drawImages(on page: Int, behind: Bool, context: CGContext) {
        for image in pageImages[page] where image.behindText == behind {
            if imageGesture?.image.id == image.id && imageGesture?.preview != nil { continue }
            drawImage(image, frame: image.frame, alpha: 1, context: context)
        }
    }

    private func drawImage(_ image: PageImage, frame: CGRect, alpha: CGFloat, context: CGContext) {
        let options = image.options
        let centered = CGRect(x: -frame.width / 2, y: -frame.height / 2,
                              width: frame.width, height: frame.height)
        context.saveGState()
        context.translateBy(x: frame.midX, y: frame.midY)
        context.rotate(by: image.radians)
        context.setAlpha(alpha * CGFloat(options.opacity))
        func mask(_ rect: CGRect) -> CGPath {
            switch options.mask {
            case CW_IMAGE_MASK_OVAL:
                CGPath(ellipseIn: rect, transform: nil)
            case CW_IMAGE_MASK_ROUNDED:
                CGPath(roundedRect: rect, cornerWidth: rect.width * 0.12,
                       cornerHeight: rect.height * 0.12, transform: nil)
            default:
                CGPath(rect: rect, transform: nil)
            }
        }
        if options.shadow != 0 {
            context.setShadow(offset: CGSize(width: 2, height: -3), blur: 8,
                              color: NSColor.black.withAlphaComponent(0.3).cgColor)
            context.beginTransparencyLayer(auxiliaryInfo: nil)
        }
        if let asset = engine.imageAsset(image.resource) {
            context.saveGState()
            context.addPath(mask(centered))
            context.clip()
            context.scaleBy(x: options.flip_x == 0 ? 1 : -1, y: options.flip_y == 0 ? -1 : 1)
            context.interpolationQuality = .high
            let width = centered.width / CGFloat(options.crop_width)
            let height = centered.height / CGFloat(options.crop_height)
            let sourceBottom = 1 - CGFloat(options.crop_y) - CGFloat(options.crop_height)
            let scaled = CGRect(x: centered.minX - width * CGFloat(options.crop_x),
                                y: centered.minY - height * sourceBottom,
                                width: width, height: height)
            context.draw(asset.renderedPixels(options), in: scaled)
            context.restoreGState()
        } else {
            context.setFillColor(NSColor.systemBlue.withAlphaComponent(0.12).cgColor)
            context.addPath(mask(centered))
            context.fillPath()
        }
        if options.border_width > 0 {
            let width = min(CGFloat(options.border_width), min(frame.width, frame.height) / 2)
            context.setStrokeColor(nativeColor(options.border_color).cgColor)
            context.setLineWidth(width)
            context.addPath(mask(centered.insetBy(dx: width / 2, dy: width / 2)))
            context.strokePath()
        }
        if options.shadow != 0 { context.endTransparencyLayer() }
        context.restoreGState()
    }

    private func drawSelection(_ frame: CGRect, angle: CGFloat, context: CGContext) {
        context.saveGState()
        context.translateBy(x: frame.midX, y: frame.midY)
        context.rotate(by: angle)
        let local = CGRect(x: -frame.width / 2, y: -frame.height / 2,
                           width: frame.width, height: frame.height)
        context.setStrokeColor(NSColor.controlAccentColor.cgColor)
        context.setLineWidth(1.5)
        context.stroke(local)
        context.setFillColor(NSColor.white.cgColor)
        for corner in ImageCorner.allCases {
            let point = corner.point(in: local)
            let handle = CGRect(x: point.x - 3.5, y: point.y - 3.5, width: 7, height: 7)
            context.fill(handle)
            context.stroke(handle)
        }
        context.restoreGState()
    }

    private func pageIndex(at point: CGPoint, nearest: Bool = false) -> Int? {
        guard !pageImages.isEmpty else { return nil }
        let stride = CGFloat(engine.pageSetup.height) + gap
        let index = Int(floor((point.y - padding) / stride))
        if nearest { return min(pageImages.count - 1, max(0, index)) }
        return pageImages.indices.contains(index) && pageRect(index).contains(point) ? index : nil
    }

    private func imageLocation(page: Int, point: CGPoint) -> ImageDropLocation {
        let candidates = pageLines[page].compactMap { index -> (UInt32, CGFloat)? in
            let line = lines[index]
            guard case .paragraph(let block) = line.target, line.start == 0 else { return nil }
            return (block, line.rect.minY)
        }
        let anchor = candidates.last { $0.1 <= point.y } ?? candidates.first
        return ImageDropLocation(page: page, point: point, anchor: anchor?.0, anchorY: anchor?.1 ?? 0)
    }

    func imageInsertionLocation() -> ImageDropLocation? {
        if let image = engine.selectedImage {
            return imageLocation(page: image.page, point: CGPoint(x: image.frame.minX + 16,
                                                                   y: image.frame.minY + 16))
        }
        if let caret = caretRect(at: head), activeTarget != nil,
           let page = pageIndex(at: caret.origin, nearest: true) {
            let paper = pageRect(page)
            return imageLocation(page: page, point: CGPoint(x: caret.minX - paper.minX,
                                                             y: caret.minY - paper.minY))
        }
        let point = CGPoint(x: visibleRect.midX, y: visibleRect.minY + min(180, visibleRect.height / 3))
        guard let page = pageIndex(at: point, nearest: true) else { return nil }
        let paper = pageRect(page)
        return imageLocation(page: page, point: CGPoint(x: point.x - paper.minX, y: point.y - paper.minY))
    }

    func prepareImageSelection() {
        unmarkText()
        activeTarget = nil
        anchor = 0
        head = 0
        pendingFormat = nil
        draggingSelection = false
        window?.makeFirstResponder(self)
        updateCaret()
        scheduleFormatRefresh()
    }

    func changeImagePlacement(_ placement: CWImagePlacement) {
        guard let selected = engine.selectedImage else { return }
        var options = selected.options
        let location = placement == CW_IMAGE_INLINE
            ? inlineLocation(page: selected.page, point: CGPoint(x: selected.frame.minX, y: selected.frame.midY))
            : imageLocation(page: selected.page, point: selected.frame.origin)
        location.position(&options, placement: placement)
        engine.updateSelectedImage(options)
    }

    private func inlineLocation(page: Int, point: CGPoint) -> ImageDropLocation {
        let candidates = pageLines[page].compactMap { index -> (VisualLine, UInt32)? in
            let line = lines[index]
            guard case .paragraph(let block) = line.target else { return nil }
            return (line, block)
        }
        guard let nearest = candidates.min(by: {
            abs($0.0.rect.midY - point.y) < abs($1.0.rect.midY - point.y)
        }) else { return imageLocation(page: page, point: point) }
        return ImageDropLocation(page: page, point: point, anchor: nearest.1,
                                 anchorY: nearest.0.rect.minY, anchorOffset: nearest.0.byte(at: point.x))
    }

    private func imageAt(_ point: CGPoint, behind: Bool) -> PageImage? {
        guard let page = pageIndex(at: point) else { return nil }
        return pageImages[page].reversed().first { image in
            guard image.behindText == behind else { return false }
            let frame = rectOnDocument(image.frame, page: page)
            let center = CGPoint(x: frame.midX, y: frame.midY)
            return frame.contains(rotatePoint(point, around: center, by: -image.radians))
        }
    }

    private func cornerAt(_ point: CGPoint, image: PageImage) -> ImageCorner? {
        let frame = rectOnDocument(image.frame, page: image.page)
        let center = CGPoint(x: frame.midX, y: frame.midY)
        let local = rotatePoint(point, around: center, by: -image.radians)
        return ImageCorner.allCases.first { corner in
            let handle = corner.point(in: frame)
            return abs(handle.x - local.x) <= 7 && abs(handle.y - local.y) <= 7
        }
    }

    private func textInk(at point: CGPoint) -> Bool {
        guard let page = pageIndex(at: point) else { return false }
        return pageCells[page].contains { rectOnDocument($0.rect, page: page).contains(point) } ||
               pageLines[page].contains { rectOnDocument(lines[$0].rect, page: page).insetBy(dx: -2, dy: 0).contains(point) }
    }

    private func beginImageGesture(_ image: PageImage, point: CGPoint, corner: ImageCorner? = nil) {
        prepareImageSelection()
        engine.selectImage(image.id)
        imageGesture = ImageGesture(image: image, frame: rectOnDocument(image.frame, page: image.page),
                                    start: point, corner: corner)
        needsDisplay = true
    }

    private func finishImageGesture() {
        guard let gesture = imageGesture else { return }
        imageGesture = nil
        needsDisplay = true
        guard let frame = gesture.preview else { return }
        let center = CGPoint(x: frame.midX, y: frame.midY)
        guard let page = pageIndex(at: center, nearest: true) else { return }
        let paper = pageRect(page)
        let location = imageLocation(page: page, point: CGPoint(x: frame.minX - paper.minX,
                                                                y: frame.minY - paper.minY))
        var options = gesture.image.options
        options.width = Float(frame.width)
        options.height = Float(frame.height)
        if options.placement == CW_IMAGE_INLINE {
            if gesture.corner == nil {
                inlineLocation(page: page, point: convertPagePoint(center, page: page))
                    .position(&options, placement: CW_IMAGE_INLINE)
            }
        } else if options.placement == CW_IMAGE_IN_FLOW && gesture.corner == nil {
            location.position(&options, placement: CW_IMAGE_ON_PAGE)
        } else if options.placement == CW_IMAGE_WITH_TEXT && page == gesture.image.page && gesture.corner != nil {
            options.x += Float(frame.minX - gesture.frame.minX)
            options.y = max(0, options.y + Float(frame.minY - gesture.frame.minY))
        } else if options.placement != CW_IMAGE_IN_FLOW {
            location.position(&options, placement: options.placement)
        }
        engine.updateSelectedImage(options)
        refresh()
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        if let pointerTracking { removeTrackingArea(pointerTracking) }
        let tracking = NSTrackingArea(rect: .zero, options: [.inVisibleRect, .activeInKeyWindow,
                                                             .cursorUpdate, .mouseMoved],
                                      owner: self)
        addTrackingArea(tracking)
        pointerTracking = tracking
    }

    override func cursorUpdate(with event: NSEvent) { updatePointer(event) }
    override func mouseMoved(with event: NSEvent) { updatePointer(event) }

    private func updatePointer(_ event: NSEvent) {
        let point = convert(event.locationInWindow, from: nil)
        if let selected = engine.selectedImage, cornerAt(point, image: selected) != nil {
            NSCursor.crosshair.set()
        } else if imageAt(point, behind: false) != nil ||
                    (!textInk(at: point) && imageAt(point, behind: true) != nil) {
            NSCursor.openHand.set()
        } else if textInk(at: point) {
            NSCursor.iBeam.set()
        } else {
            NSCursor.arrow.set()
        }
    }

    private func imageFiles(_ pasteboard: NSPasteboard) -> [URL] {
        let urls = pasteboard.readObjects(forClasses: [NSURL.self],
                                          options: [.urlReadingFileURLsOnly: true]) as? [URL] ?? []
        return urls.filter { url in
            (try? url.resourceValues(forKeys: [.contentTypeKey]).contentType)?.conforms(to: .image) == true ||
            UTType(filenameExtension: url.pathExtension)?.conforms(to: .image) == true
        }
    }

    private func pastedImages(_ pasteboard: NSPasteboard) -> [ImageAsset] {
        let files = imageFiles(pasteboard)
        if !files.isEmpty { return files.compactMap(ImageAsset.init(url:)) }
        for type in [NSPasteboard.PasteboardType.png, .tiff] {
            if let data = pasteboard.data(forType: type), let asset = ImageAsset(data: data, name: "Pasted image") {
                return [asset]
            }
        }
        return []
    }

    override func draggingEntered(_ sender: any NSDraggingInfo) -> NSDragOperation {
        draggingUpdated(sender)
    }

    override func draggingUpdated(_ sender: any NSDraggingInfo) -> NSDragOperation {
        let pasteboard = sender.draggingPasteboard
        let supportsImage = pasteboard.availableType(from: [.png, .tiff]) != nil || !imageFiles(pasteboard).isEmpty
        let target = supportsImage ? pageIndex(at: convert(sender.draggingLocation, from: nil)) : nil
        if dropPage != target { dropPage = target; needsDisplay = true }
        return target == nil ? [] : .copy
    }

    override func draggingExited(_ sender: (any NSDraggingInfo)?) {
        dropPage = nil
        needsDisplay = true
    }

    override func performDragOperation(_ sender: any NSDraggingInfo) -> Bool {
        defer { dropPage = nil; needsDisplay = true }
        let point = convert(sender.draggingLocation, from: nil)
        guard let page = pageIndex(at: point) else { return false }
        let local = convertPagePoint(point, page: page)
        let location = imageLocation(page: page, point: local)
        let assets = pastedImages(sender.draggingPasteboard)
        if !assets.isEmpty { prepareImageSelection() }
        let added = engine.importImages(assets, at: location, standalone: true)
        refresh()
        return added
    }

    private func convertPagePoint(_ point: CGPoint, page: Int) -> CGPoint {
        let origin = pageRect(page).origin
        return CGPoint(x: point.x - origin.x, y: point.y - origin.y)
    }

    private func hit(_ point: CGPoint, restrictingTo target: EditorTextTarget? = nil) -> (index: Int, byte: Int)? {
        let stride = CGFloat(engine.pageSetup.height) + gap
        let indices: [Int]
        let isCellHit: Bool
        if let target {
            indices = targetLines[target] ?? []
            isCellHit = false
        } else {
            guard point.y >= padding else { return nil }
            let page = Int((point.y - padding) / stride)
            guard pageLines.indices.contains(page), pageRect(page).contains(point) else { return nil }
            let origin = pageRect(page).origin
            let local = CGPoint(x: point.x - origin.x, y: point.y - origin.y)
            if let cell = pageCells[page].first(where: { $0.rect.contains(local) }) {
                indices = Array(cell.lines)
                isCellHit = true
            } else {
                indices = pageLines[page].filter {
                    if case .paragraph = lines[$0].target { return true }
                    return false
                }
                isCellHit = false
            }
        }
        var match: (index: Int, distance: CGFloat)?
        for index in indices {
            let line = lines[index]
            let rect = rectOnDocument(line.rect, page: line.page)
            let distance = abs(rect.midY - point.y)
            if target == nil && !isCellHit && distance > rect.height / 2 + 3 { continue }
            if distance < (match?.distance ?? .infinity) { match = (index, distance) }
        }
        guard let index = match?.index else { return nil }
        let line = lines[index]
        return (index, line.byte(at: point.x - pageRect(line.page).minX))
    }

    override func mouseDown(with event: NSEvent) {
        unmarkText()
        let point = convert(event.locationInWindow, from: nil)
        if let selected = engine.selectedImage, let corner = cornerAt(point, image: selected) {
            beginImageGesture(selected, point: point, corner: corner)
            return
        }
        if let image = imageAt(point, behind: false) {
            beginImageGesture(image, point: point)
            return
        }
        if (!textInk(at: point) || event.modifierFlags.contains(.option)), let image = imageAt(point, behind: true) {
            beginImageGesture(image, point: point)
            return
        }
        if engine.selectedImage != nil {
            engine.selectImage(nil)
            needsDisplay = true
        }
        if let result = hit(point) {
            activate(lines[result.index].target, atByte: result.byte, line: result.index,
                     extending: event.modifierFlags.contains(.shift))
            if event.clickCount == 2 { selectWord() }
            draggingSelection = true
            return
        }
        draggingSelection = false
    }

    override func mouseDragged(with event: NSEvent) {
        if var gesture = imageGesture {
            autoscroll(with: event)
            gesture.update(to: convert(event.locationInWindow, from: nil),
                           toggleAspectLock: event.modifierFlags.contains(.shift))
            imageGesture = gesture
            if gesture.corner == nil { NSCursor.closedHand.set() }
            needsDisplay = true
            return
        }
        guard draggingSelection, let activeTarget else { return }
        autoscroll(with: event)
        if let result = hit(convert(event.locationInWindow, from: nil), restrictingTo: activeTarget),
           let index = utf16Offset(result.byte, in: visibleText) {
            setHead(nearestBoundary(index), extending: true, line: result.index)
        }
    }

    override func mouseUp(with event: NSEvent) {
        draggingSelection = false
        if imageGesture != nil {
            finishImageGesture()
            updatePointer(event)
        }
    }

    private func activate(_ target: EditorTextTarget, atByte byte: Int, line: Int?, extending: Bool) {
        let sameTarget = target == activeTarget
        if !sameTarget {
            guard let edit = engine.beginEdit(target) else { return }
            committedText = edit.text
            activeTarget = target
            preferredPage = nil
        }
        let offset = nearestBoundary(utf16Offset(byte, in: committedText) ?? 0)
        window?.makeFirstResponder(self)
        setHead(offset, extending: extending && sameTarget, line: line)
    }

    private var visibleText: String {
        guard let composition else { return committedText }
        return (committedText as NSString).replacingCharacters(in: composition.baseRange, with: composition.text)
    }

    private func bytes(for range: NSRange, in text: String) -> Range<Int>? {
        let count = text.utf16.count
        guard range.location <= count, range.length <= count - range.location,
              let start = byteOffset(range.location, in: text),
              let end = byteOffset(NSMaxRange(range), in: text) else { return nil }
        return start..<end
    }

    private func nearestBoundary(_ index: Int) -> Int {
        let text = visibleText as NSString
        guard index > 0 && index < text.length else { return min(max(0, index), text.length) }
        let cluster = text.rangeOfComposedCharacterSequence(at: index)
        return index - cluster.location < NSMaxRange(cluster) - index ? cluster.location : NSMaxRange(cluster)
    }

    private func selectWord() {
        let text = committedText as NSString
        var match: NSRange?
        text.enumerateSubstrings(in: NSRange(location: 0, length: text.length), options: [.byWords, .substringNotRequired]) {
            _, range, _, stop in
            if range.location <= self.head && self.head <= NSMaxRange(range) {
                match = range
                stop.pointee = true
            }
        }
        if let match {
            anchor = match.location
            setHead(NSMaxRange(match), extending: true, line: preferredLine)
        }
    }

    private func setHead(_ index: Int, extending: Bool, line: Int? = nil, keepColumn: Bool = false) {
        pendingFormat = nil
        if !extending { anchor = index }
        head = index
        preferredLine = line
        if let line { preferredPage = lines[line].page }
        if !keepColumn { verticalX = nil }
        updateCaret(reveal: true)
        scheduleFormatRefresh()
    }

    private func scheduleFormatRefresh() {
        guard !formatRefreshScheduled else { return }
        formatRefreshScheduled = true
        Task { @MainActor [weak self] in
            guard let self else { return }
            self.formatRefreshScheduled = false
            self.engine.updateFormatting(self.currentFormat())
        }
    }

    private func currentFormat() -> InlineFormat? {
        if let pendingFormat { return pendingFormat.value }
        guard let activeTarget,
              let range = bytes(for: composition?.baseRange ?? selectedRange(), in: committedText),
              let edit = engine.beginEdit(activeTarget) else { return nil }
        return edit.formatting(in: range)
    }

    func applyFormat(_ change: FormatChange) {
        unmarkText()
        guard let activeTarget, let bytes = bytes(for: selectedRange(), in: committedText),
              let edit = engine.beginEdit(activeTarget),
              var format = pendingFormat?.value ?? edit.formatting(in: bytes) else { return }
        if case .alignment(let alignment) = change {
            guard edit.align(alignment), engine.apply(edit) else { NSSound.beep(); return }
            pendingFormat?.value.alignment = alignment
        } else {
            let field = format.apply(change)
            if bytes.isEmpty && !committedText.isEmpty {
                pendingFormat = (format, (pendingFormat?.fields ?? 0) | field)
            } else {
                guard edit.format(bytes, as: format, fields: field), engine.apply(edit) else {
                    NSSound.beep()
                    return
                }
                pendingFormat = nil
            }
        }
        window?.makeFirstResponder(self)
        refresh()
        updateCaret(reveal: true)
        scheduleFormatRefresh()
    }

    private func lineIndex(at byte: Int) -> Int? {
        if let preferredLine, lines.indices.contains(preferredLine) {
            let line = lines[preferredLine]
            if line.target == activeTarget && (line.start...line.end).contains(byte) { return preferredLine }
        }
        guard let activeTarget else { return nil }
        let candidates = (targetLines[activeTarget] ?? []).filter { index in
            let line = lines[index]
            return (line.start...line.end).contains(byte)
        }
        // Keep the caret in the copy of a repeated header that the user clicked.
        if let preferredPage,
           let closest = candidates.reversed().min(by: {
               abs(lines[$0].page - preferredPage) < abs(lines[$1].page - preferredPage)
           }) { return closest }
        return candidates.last
    }

    private func caretRect(at index: Int) -> CGRect? {
        guard let byte = byteOffset(index, in: visibleText), let lineIndex = lineIndex(at: byte) else { return nil }
        let line = lines[lineIndex]
        return rectOnDocument(line.caret(at: byte), page: line.page)
    }

    private func updateCaret(reveal: Bool = false, focused: Bool? = nil) {
        needsDisplay = true
        guard let byte = byteOffset(head, in: visibleText), let index = lineIndex(at: byte),
              focused ?? (window?.firstResponder === self) else {
            insertionIndicator.displayMode = .hidden
            return
        }
        let line = lines[index]
        preferredPage = line.page
        let rect = rectOnDocument(line.caret(at: byte), page: line.page)
        insertionIndicator.frame = rect
        insertionIndicator.displayMode = selectedRange().length == 0 ? .automatic : .hidden
        if reveal { scrollToVisible(rect.insetBy(dx: -10, dy: -24)) }
        inputContext?.invalidateCharacterCoordinates()
    }

    override func keyDown(with event: NSEvent) {
        guard activeTarget != nil || engine.selectedImage != nil else {
            super.keyDown(with: event)
            return
        }
        interpretKeyEvents([event])
    }

    func selectedRange() -> NSRange { NSRange(location: min(anchor, head), length: abs(anchor - head)) }
    func markedRange() -> NSRange { composition?.range ?? NSRange(location: NSNotFound, length: 0) }
    func hasMarkedText() -> Bool { composition != nil }
    func validAttributesForMarkedText() -> [NSAttributedString.Key] { [] }

    func attributedSubstring(forProposedRange range: NSRange, actualRange: NSRangePointer?) -> NSAttributedString? {
        guard bytes(for: range, in: visibleText) != nil else { return nil }
        actualRange?.pointee = range
        return NSAttributedString(string: (visibleText as NSString).substring(with: range))
    }

    func firstRect(forCharacterRange range: NSRange, actualRange: NSRangePointer?) -> NSRect {
        guard let window, let rect = caretRect(at: range.location) else { return .zero }
        actualRange?.pointee = NSRange(location: range.location, length: 0)
        return window.convertToScreen(convert(rect, to: nil))
    }

    func characterIndex(for point: NSPoint) -> Int {
        guard let window, let activeTarget,
              let result = hit(convert(window.convertPoint(fromScreen: point), from: nil), restrictingTo: activeTarget)
        else { return NSNotFound }
        return utf16Offset(result.byte, in: visibleText) ?? NSNotFound
    }

    private func inputString(_ value: Any) -> String? {
        let string = (value as? NSAttributedString)?.string ?? value as? String
        return string?.replacingOccurrences(of: "\r\n", with: "\n")
            .replacingOccurrences(of: "\r", with: "\n")
    }

    private func replace(_ range: NSRange, with text: String) {
        guard let activeTarget, let bytes = bytes(for: range, in: committedText),
              let edit = engine.beginEdit(activeTarget), stageReplacement(edit, bytes, text),
              engine.apply(edit) else { NSSound.beep(); return }
        committedText = (committedText as NSString).replacingCharacters(in: range, with: text)
        composition = nil
        anchor = range.location + text.utf16.count
        head = anchor
        preferredLine = nil
        verticalX = nil
        refresh()
        updateCaret(reveal: true)
        scheduleFormatRefresh()
    }

    private func stageReplacement(_ edit: DocumentTextEdit, _ bytes: Range<Int>, _ text: String) -> Bool {
        guard edit.replace(bytes, with: text) else { return false }
        guard let pendingFormat, !text.isEmpty else { return true }
        let inserted = bytes.lowerBound..<(bytes.lowerBound + text.utf8.count)
        return edit.format(inserted, as: pendingFormat.value, fields: pendingFormat.fields)
    }

    func insertText(_ value: Any, replacementRange: NSRange) {
        guard engine.selectedImage == nil else { return }
        guard let text = inputString(value) else { return }
        if let composition {
            let range = replacementRange.location == NSNotFound ? composition.range : replacementRange
            guard bytes(for: range, in: visibleText) != nil else { return }
            if range == composition.range {
                replace(composition.baseRange, with: text)
            } else {
                unmarkText()
                replace(range, with: text)
            }
        } else {
            replace(replacementRange.location == NSNotFound ? selectedRange() : replacementRange, with: text)
        }
    }

    func setMarkedText(_ value: Any, selectedRange: NSRange, replacementRange: NSRange) {
        guard let activeTarget, let text = inputString(value) else { return }
        let existing = composition
        let base = existing?.baseRange ?? (replacementRange.location == NSNotFound ? self.selectedRange() : replacementRange)
        let markedText: String
        if let existing, replacementRange.location != NSNotFound, replacementRange != existing.range {
            guard replacementRange.location >= existing.range.location,
                  replacementRange.location <= NSMaxRange(existing.range),
                  replacementRange.length <= NSMaxRange(existing.range) - replacementRange.location else { return }
            let local = NSRange(location: replacementRange.location - existing.range.location,
                                length: replacementRange.length)
            guard bytes(for: local, in: existing.text) != nil else { return }
            markedText = (existing.text as NSString).replacingCharacters(in: local, with: text)
        } else {
            markedText = text
        }
        if markedText.isEmpty { cancelComposition(); return }
        guard let bytes = bytes(for: base, in: committedText),
              let edit = engine.beginEdit(activeTarget), stageReplacement(edit, bytes, markedText),
              engine.showPreview(edit) else { NSSound.beep(); return }
        composition = Composition(baseRange: base, text: markedText,
                                  previousAnchor: existing?.previousAnchor ?? anchor,
                                  previousHead: existing?.previousHead ?? head)
        let offset = min(selectedRange.location, markedText.utf16.count)
        anchor = base.location + offset
        head = anchor + min(selectedRange.length, markedText.utf16.count - offset)
        preferredLine = nil
        refresh()
        updateCaret(reveal: true)
    }

    func unmarkText() {
        if let composition { replace(composition.baseRange, with: composition.text) }
    }

    private func cancelComposition() {
        guard let composition else { return }
        self.composition = nil
        anchor = composition.previousAnchor
        head = composition.previousHead
        engine.clearPreview()
        refresh()
    }

    @objc func copy(_ sender: Any?) {
        if let image = engine.selectedImage {
            copyImage(image)
            return
        }
        let range = selectedRange()
        guard range.length > 0 else { return }
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString((visibleText as NSString).substring(with: range), forType: .string)
    }

    @objc func cut(_ sender: Any?) {
        if let image = engine.selectedImage {
            if copyImage(image) {
                engine.deleteSelectedImage()
                refresh()
            }
            return
        }
        unmarkText()
        guard selectedRange().length > 0 else { return }
        copy(sender)
        replace(selectedRange(), with: "")
    }

    @objc func paste(_ sender: Any?) {
        let assets = pastedImages(.general)
        if !assets.isEmpty {
            let location = imageInsertionLocation()
            prepareImageSelection()
            _ = engine.importImages(assets, at: location)
            refresh()
            return
        }
        guard let text = NSPasteboard.general.string(forType: .string) else { return }
        insertText(text, replacementRange: NSRange(location: NSNotFound, length: 0))
    }

    override func selectAll(_ sender: Any?) {
        unmarkText()
        anchor = 0
        setHead(committedText.utf16.count, extending: true)
    }

    override func doCommand(by selector: Selector) {
        if engine.selectedImage != nil && imageCommand(NSStringFromSelector(selector)) { return }
        switch NSStringFromSelector(selector) {
        case "insertNewline:", "insertLineBreak:":
            insertText("\n", replacementRange: NSRange(location: NSNotFound, length: 0))
        case "insertTab:" where isEditingCell: moveToCell(by: 1)
        case "insertBacktab:" where isEditingCell: moveToCell(by: -1)
        case "deleteBackward:": delete(forward: false)
        case "deleteForward:": delete(forward: true)
        case "moveLeft:", "moveBackward:": moveHorizontally(forward: false, extending: false)
        case "moveRight:", "moveForward:": moveHorizontally(forward: true, extending: false)
        case "moveLeftAndModifySelection:", "moveBackwardAndModifySelection:":
            moveHorizontally(forward: false, extending: true)
        case "moveRightAndModifySelection:", "moveForwardAndModifySelection:":
            moveHorizontally(forward: true, extending: true)
        case "moveUp:": moveVertically(by: -1, extending: false)
        case "moveDown:": moveVertically(by: 1, extending: false)
        case "moveUpAndModifySelection:": moveVertically(by: -1, extending: true)
        case "moveDownAndModifySelection:": moveVertically(by: 1, extending: true)
        case "moveToBeginningOfLine:", "moveToLeftEndOfLine:": moveToLineEdge(end: false, extending: false)
        case "moveToEndOfLine:", "moveToRightEndOfLine:": moveToLineEdge(end: true, extending: false)
        case "moveToBeginningOfLineAndModifySelection:", "moveToLeftEndOfLineAndModifySelection:":
            moveToLineEdge(end: false, extending: true)
        case "moveToEndOfLineAndModifySelection:", "moveToRightEndOfLineAndModifySelection:":
            moveToLineEdge(end: true, extending: true)
        case "cancelOperation:": cancelComposition()
        default: super.doCommand(by: selector)
        }
    }

    @discardableResult
    private func copyImage(_ image: PageImage) -> Bool {
        guard let asset = engine.imageAsset(image.resource) else { return false }
        let bound = max(image.bounds.width, image.bounds.height)
        guard bound > 0 else { return false }
        let scale = min(4096 / bound, max(1, CGFloat(asset.pixels.width) / image.frame.width))
        let width = max(1, Int((image.bounds.width * scale).rounded(.up)))
        let height = max(1, Int((image.bounds.height * scale).rounded(.up)))
        guard let context = CGContext(data: nil, width: width, height: height,
                                      bitsPerComponent: 8, bytesPerRow: 0,
                                      space: CGColorSpace(name: CGColorSpace.sRGB) ?? CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return false }
        context.translateBy(x: 0, y: CGFloat(height))
        context.scaleBy(x: scale, y: -scale)
        drawImage(image, frame: image.frame.offsetBy(dx: -image.bounds.minX, dy: -image.bounds.minY),
                  alpha: 1, context: context)
        guard let result = context.makeImage(),
              let data = NSBitmapImageRep(cgImage: result).representation(using: .png, properties: [:])
        else { return false }
        NSPasteboard.general.clearContents()
        return NSPasteboard.general.setData(data, forType: .png)
    }

    private func imageCommand(_ command: String) -> Bool {
        let step: Float = NSEvent.modifierFlags.contains(.shift) ? 10 : 1
        switch command {
        case "deleteBackward:", "deleteForward:":
            engine.deleteSelectedImage()
        case "cancelOperation:":
            imageGesture = nil
            engine.selectImage(nil)
        case "moveLeft:", "moveLeftAndModifySelection:":
            nudgeImage(x: -step, y: 0)
        case "moveRight:", "moveRightAndModifySelection:":
            nudgeImage(x: step, y: 0)
        case "moveUp:", "moveUpAndModifySelection:":
            nudgeImage(x: 0, y: -step)
        case "moveDown:", "moveDownAndModifySelection:":
            nudgeImage(x: 0, y: step)
        default: return false
        }
        refresh()
        needsDisplay = true
        return true
    }

    private func nudgeImage(x: Float, y: Float) {
        guard let image = engine.selectedImage else { return }
        var options = image.options
        guard options.placement != CW_IMAGE_INLINE else { return }
        if options.placement == CW_IMAGE_IN_FLOW {
            let location = imageLocation(page: image.page, point: image.frame.origin)
            location.position(&options, placement: CW_IMAGE_ON_PAGE)
        }
        options.x += x
        options.y += y
        engine.updateSelectedImage(options)
    }

    private var isEditingCell: Bool {
        if case .cell = activeTarget { return true }
        return false
    }

    private func moveToCell(by direction: Int) {
        unmarkText()
        guard case .cell(let table, _, _) = activeTarget,
              let activeTarget, let index = textOrder.firstIndex(of: activeTarget),
              textOrder.indices.contains(index + direction) else { return }
        let neighbor = textOrder[index + direction]
        guard case .cell(let neighborTable, _, _) = neighbor, neighborTable == table else { return }
        activateEdge(of: neighbor, end: false)
    }

    private func activateEdge(of target: EditorTextTarget, end: Bool) {
        guard let indices = targetLines[target],
              let edge = end ? indices.last : indices.first else { return }
        let byte = end ? lines[edge].end : lines[edge].start
        let page = preferredPage ?? lines[edge].page
        let nearest = indices.filter { (lines[$0].start...lines[$0].end).contains(byte) }
            .min { abs(lines[$0].page - page) < abs(lines[$1].page - page) }
        activate(target, atByte: byte, line: nearest ?? edge, extending: false)
    }

    private func adjacentBoundary(forward: Bool) -> Int {
        let text = committedText as NSString
        if forward {
            return head < text.length ? NSMaxRange(text.rangeOfComposedCharacterSequence(at: head)) : head
        }
        return head > 0 ? text.rangeOfComposedCharacterSequence(at: head - 1).location : head
    }

    private func delete(forward: Bool) {
        unmarkText()
        let other = adjacentBoundary(forward: forward)
        let selection = selectedRange()
        let range = selection.length > 0 ? selection : NSRange(location: min(other, head), length: abs(other - head))
        if range.length > 0 { replace(range, with: "") }
    }

    private func moveHorizontally(forward: Bool, extending: Bool) {
        unmarkText()
        let selection = selectedRange()
        if !extending && selection.length > 0 {
            setHead(forward ? NSMaxRange(selection) : selection.location, extending: false)
            return
        }
        let adjacent = adjacentBoundary(forward: forward)
        if adjacent == head, !extending, let activeTarget,
           let index = textOrder.firstIndex(of: activeTarget),
           textOrder.indices.contains(index + (forward ? 1 : -1)) {
            activateEdge(of: textOrder[index + (forward ? 1 : -1)], end: !forward)
        } else {
            setHead(adjacent, extending: extending)
        }
    }

    private func moveVertically(by direction: Int, extending: Bool) {
        unmarkText()
        guard let byte = byteOffset(head, in: committedText), let current = lineIndex(at: byte) else { return }
        let currentLine = lines[current]
        let x = verticalX ?? currentLine.caret(at: byte).minX
        let y = rectOnDocument(currentLine.rect, page: currentLine.page).midY
        var closest: (index: Int, dy: CGFloat, dx: CGFloat)?
        for index in lines.indices {
            let candidate = lines[index]
            if extending && candidate.target != activeTarget { continue }
            if case .cell(let table, _, let column) = currentLine.target,
               case .cell(let otherTable, _, let otherColumn) = candidate.target,
               otherTable == table && otherColumn != column { continue }
            let dy = (rectOnDocument(candidate.rect, page: candidate.page).midY - y) * CGFloat(direction)
            guard dy > 0 else { continue }
            let dx = max(candidate.rect.minX - x, x - candidate.rect.maxX, 0)
            if let closest, dy > closest.dy || (dy == closest.dy && dx >= closest.dx) { continue }
            closest = (index, dy, dx)
        }
        guard let next = closest?.index else { return }
        let line = lines[next]
        let target = line.byte(at: x)
        if line.target != activeTarget {
            if !extending { activate(line.target, atByte: target, line: next, extending: false) }
        } else if let index = utf16Offset(target, in: committedText) {
            setHead(nearestBoundary(index), extending: extending, line: next, keepColumn: true)
        }
        verticalX = x
    }

    private func moveToLineEdge(end: Bool, extending: Bool) {
        unmarkText()
        guard let byte = byteOffset(head, in: committedText), let index = lineIndex(at: byte),
              let offset = utf16Offset(end ? lines[index].end : lines[index].start, in: committedText) else { return }
        setHead(offset, extending: extending, line: index)
    }
}
