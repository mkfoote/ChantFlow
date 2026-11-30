import AppKit
import CWordCore
import CoreImage
import ImageIO
import SwiftUI
import UniformTypeIdentifiers

@MainActor
final class ImageAsset {
    private static let imageContext = CIContext(options: [.cacheIntermediates: false])
    let name: String
    let pixels: CGImage
    let original: Data
    let type: UTType?
    private var adjustments: SIMD3<Float>?
    private var adjustedPixels: CGImage?

    convenience init?(url: URL) {
        guard url.isFileURL,
              let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .fileSizeKey]),
              values.isRegularFile == true,
              let size = values.fileSize, size <= 128 * 1024 * 1024,
              let data = try? Data(contentsOf: url) else { return nil }
        self.init(data: data, name: url.deletingPathExtension().lastPathComponent)
    }

    init?(data: Data, name: String) {
        guard !data.isEmpty, data.count <= 128 * 1024 * 1024,
              let source = CGImageSourceCreateWithData(data as CFData, nil) else { return nil }
        let options = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: 8192,
            kCGImageSourceShouldCacheImmediately: true
        ] as CFDictionary
        guard let pixels = CGImageSourceCreateThumbnailAtIndex(source, 0, options) else { return nil }
        self.name = name
        self.pixels = pixels
        self.original = data
        self.type = CGImageSourceGetType(source).flatMap { UTType($0 as String) }
    }

    var aspect: CGFloat { CGFloat(pixels.width) / CGFloat(pixels.height) }

    func renderedPixels(_ options: CWImageOptions) -> CGImage {
        let settings = SIMD3(options.brightness, options.contrast, options.saturation)
        guard settings != SIMD3(0, 1, 1) else { return pixels }
        if settings == adjustments, let adjustedPixels { return adjustedPixels }
        let image = CIImage(cgImage: pixels)
        let result = image.applyingFilter("CIColorControls", parameters: [
            kCIInputBrightnessKey: options.brightness,
            kCIInputContrastKey: options.contrast,
            kCIInputSaturationKey: options.saturation
        ])
        let rendered = Self.imageContext.createCGImage(result, from: image.extent) ?? pixels
        adjustments = settings
        adjustedPixels = rendered
        return rendered
    }
}

struct PageImage {
    let id: UInt32
    let page: Int
    var frame: CGRect
    let bounds: CGRect
    var options: CWImageOptions
    let resource: String
    let description: String
    let metadata: String

    init(_ item: CWLayoutItem, page: Int) {
        id = item.block_index
        self.page = page
        frame = CGRect(x: CGFloat(item.x), y: CGFloat(item.y),
                       width: CGFloat(item.width), height: CGFloat(item.height))
        let box = item.image_bounds
        bounds = CGRect(x: CGFloat(box.x), y: CGFloat(box.y),
                        width: CGFloat(box.width), height: CGFloat(box.height))
        options = item.image
        resource = item.resource.map { String(cString: $0) } ?? ""
        description = item.image_description.map { String(cString: $0) } ?? ""
        metadata = item.image_metadata.map { String(cString: $0) } ?? ""
    }

    var behindText: Bool {
        options.placement != CW_IMAGE_IN_FLOW && options.placement != CW_IMAGE_INLINE &&
        options.wrap == CW_IMAGE_BEHIND
    }
    var radians: CGFloat { CGFloat(options.rotation.truncatingRemainder(dividingBy: 360)) * .pi / 180 }
}

struct ImageDropLocation {
    let page: Int
    let point: CGPoint
    let anchor: UInt32?
    let anchorY: CGFloat
    var anchorOffset = 0

    func position(_ options: inout CWImageOptions, placement: CWImagePlacement) {
        let noAnchor = Int(bitPattern: UInt.max)
        options.x = Float(point.x)
        options.page = page
        options.placement = placement
        options.anchor_offset = anchorOffset
        if placement == CW_IMAGE_ON_PAGE {
            options.anchor = noAnchor
            options.y = Float(point.y)
        } else {
            options.anchor = anchor.map(Int.init) ?? noAnchor
            options.y = Float(max(0, point.y - anchorY))
            if (placement == CW_IMAGE_WITH_TEXT || placement == CW_IMAGE_INLINE) && anchor == nil {
                options.placement = CW_IMAGE_ON_PAGE
            }
        }
    }
}

struct ImageInspector: View {
    @ObservedObject var engine: EditorEngine
    @State private var cropExpanded = false
    @State private var adjustmentExpanded = false

    var body: some View {
        if let image = engine.selectedImage {
            ScrollView {
                VStack(alignment: .leading, spacing: 12) {
                    Text("Image Options").font(.headline)
                    Picker("Placement", selection: Binding(
                        get: { image.options.placement.rawValue },
                        set: { engine.editor?.changeImagePlacement(CWImagePlacement(rawValue: $0)) })) {
                        Text("Stay on Page").tag(CW_IMAGE_ON_PAGE.rawValue)
                        Text("Move with Text").tag(CW_IMAGE_WITH_TEXT.rawValue)
                        Text("In Text Flow").tag(CW_IMAGE_IN_FLOW.rawValue)
                        Text("Inline with Text").tag(CW_IMAGE_INLINE.rawValue)
                    }
                    if image.options.placement == CW_IMAGE_IN_FLOW {
                        Picker("Alignment", selection: Binding(
                            get: { image.options.alignment.rawValue },
                            set: { raw in update { $0.alignment = CWAlignment(rawValue: raw) } })) {
                            Text("Left").tag(CW_ALIGN_LEFT.rawValue)
                            Text("Center").tag(CW_ALIGN_CENTER.rawValue)
                            Text("Right").tag(CW_ALIGN_RIGHT.rawValue)
                        }
                    } else if image.options.placement != CW_IMAGE_INLINE {
                        Picker("Text Wrap", selection: Binding(
                            get: { image.options.wrap.rawValue },
                            set: { raw in update { $0.wrap = CWImageWrap(rawValue: raw) } })) {
                            Text("Around").tag(CW_IMAGE_AROUND.rawValue)
                            Text("Above & Below").tag(CW_IMAGE_ABOVE_BELOW.rawValue)
                            Text("In Front of Text").tag(CW_IMAGE_IN_FRONT.rawValue)
                            Text("Behind Text").tag(CW_IMAGE_BEHIND.rawValue)
                        }
                        HStack {
                            number("X", value: Double(image.frame.minX)) { move(x: $0) }
                            number("Y", value: Double(image.frame.minY)) { move(y: $0) }
                        }
                    }
                    if image.options.placement != CW_IMAGE_INLINE &&
                        (image.options.placement == CW_IMAGE_IN_FLOW ||
                         image.options.wrap == CW_IMAGE_AROUND || image.options.wrap == CW_IMAGE_ABOVE_BELOW) {
                        number("Wrap Spacing", value: Double(image.options.spacing)) { value in
                            update { $0.spacing = Float(min(144, max(0, value))) }
                        }
                    }

                    Divider()
                    HStack {
                        number("Width", value: Double(image.frame.width)) { resize($0, isWidth: true) }
                        number("Height", value: Double(image.frame.height)) { resize($0, isWidth: false) }
                    }
                    Toggle("Lock aspect ratio", isOn: flag(\.lock_aspect))
                    HStack {
                        number("Rotation", value: Double(image.options.rotation)) { value in
                            update { $0.rotation = Float(value.truncatingRemainder(dividingBy: 360)) }
                        }
                        Button { update { $0.rotation = ($0.rotation - 90).truncatingRemainder(dividingBy: 360) } } label: {
                            Image(systemName: "rotate.left")
                        }.help("Rotate Left")
                        Button { update { $0.rotation = ($0.rotation + 90).truncatingRemainder(dividingBy: 360) } } label: {
                            Image(systemName: "rotate.right")
                        }.help("Rotate Right")
                    }
                    HStack {
                        Toggle("Flip Horizontally", isOn: flag(\.flip_x))
                        Toggle("Flip Vertically", isOn: flag(\.flip_y))
                    }
                    DisclosureGroup("Crop", isExpanded: $cropExpanded) {
                        let o = image.options
                        VStack(alignment: .leading) {
                            HStack {
                                number("Left %", value: Double(o.crop_x) * 100) { crop(0, $0) }
                                number("Right %", value: Double(1 - o.crop_x - o.crop_width) * 100) { crop(1, $0) }
                            }
                            HStack {
                                number("Top %", value: Double(o.crop_y) * 100) { crop(2, $0) }
                                number("Bottom %", value: Double(1 - o.crop_y - o.crop_height) * 100) { crop(3, $0) }
                            }
                            Button("Reset Crop") { update {
                                $0.crop_x = 0; $0.crop_y = 0; $0.crop_width = 1; $0.crop_height = 1
                                adjustCropAspect(&$0, for: image.resource)
                            } }
                        }.padding(.top, 6)
                    }
                    Picker("Mask", selection: Binding(get: { image.options.mask.rawValue },
                        set: { value in update { $0.mask = CWImageMask(rawValue: value) } })) {
                        Text("Rectangle").tag(CW_IMAGE_MASK_RECTANGLE.rawValue)
                        Text("Rounded Rectangle").tag(CW_IMAGE_MASK_ROUNDED.rawValue)
                        Text("Oval").tag(CW_IMAGE_MASK_OVAL.rawValue)
                    }
                    Divider()
                    HStack {
                        number("Opacity %", value: Double(image.options.opacity) * 100) { value in
                            update { $0.opacity = Float(min(100, max(0, value)) / 100) }
                        }
                        number("Border", value: Double(image.options.border_width)) { value in
                            update { $0.border_width = Float(min(24, max(0, value))) }
                        }
                    }
                    if image.options.border_width > 0 {
                        ColorPicker("Border color", selection: Binding(get: {
                            let c = image.options.border_color
                            return Color(.sRGB, red: Double(c.r) / 255, green: Double(c.g) / 255,
                                         blue: Double(c.b) / 255, opacity: Double(c.a) / 255)
                        }, set: { color in
                            guard let rgb = NSColor(color).usingColorSpace(.sRGB) else { return }
                            func byte(_ value: CGFloat) -> UInt8 {
                                UInt8((min(1, max(0, value)) * 255).rounded())
                            }
                            update { $0.border_color = CWColor(r: byte(rgb.redComponent),
                                g: byte(rgb.greenComponent), b: byte(rgb.blueComponent), a: byte(rgb.alphaComponent)) }
                        }))
                    }
                    Toggle("Shadow", isOn: flag(\.shadow))
                    DisclosureGroup("Color Adjustments", isExpanded: $adjustmentExpanded) {
                        number("Brightness", value: Double(image.options.brightness)) { value in
                            update { $0.brightness = Float(min(1, max(-1, value))) }
                        }
                        number("Contrast", value: Double(image.options.contrast)) { value in
                            update { $0.contrast = Float(min(2, max(0, value))) }
                        }
                        number("Saturation", value: Double(image.options.saturation)) { value in
                            update { $0.saturation = Float(min(2, max(0, value))) }
                        }
                        Button("Reset Adjustments") {
                            update { $0.brightness = 0; $0.contrast = 1; $0.saturation = 1 }
                        }
                    }
                    HStack {
                        Button("Bring Forward") { engine.moveSelectedImageLayer(by: 1) }
                        Button("Send Backward") { engine.moveSelectedImageLayer(by: -1) }
                    }
                    TextField("Image description", text: Binding(
                        get: { image.description }, set: { engine.describeSelectedImage($0) }),
                              prompt: Text("Describe the image for accessibility"))
                    HStack {
                        Button("Replace…") { engine.chooseImage(replacing: true) }
                        Button("Save Original…") { engine.saveOriginalImage() }
                        Spacer()
                        Button("Delete", role: .destructive) { engine.deleteSelectedImage() }
                    }
                }
                .padding(14)
            }
            .frame(width: 315, height: 520)
        }
    }

    private func number(_ label: String, value: Double, apply: @escaping (Double) -> Void) -> some View {
        VStack(alignment: .leading, spacing: 3) {
            Text(label).font(.caption).foregroundStyle(.secondary)
            TextField(label, value: Binding(get: { value }, set: { if $0.isFinite { apply($0) } }),
                      format: .number.precision(.fractionLength(0...1)))
                .labelsHidden()
                .monospacedDigit()
        }
    }

    private func update(_ apply: (inout CWImageOptions) -> Void) {
        guard var options = engine.selectedImage?.options else { return }
        apply(&options)
        engine.updateSelectedImage(options)
    }

    private func flag(_ keyPath: WritableKeyPath<CWImageOptions, UInt8>) -> Binding<Bool> {
        Binding(get: { (engine.selectedImage?.options[keyPath: keyPath] ?? 0) != 0 },
                set: { value in update { $0[keyPath: keyPath] = value ? 1 : 0 } })
    }

    private func resize(_ value: Double, isWidth: Bool) {
        guard let image = engine.selectedImage else { return }
        let dimension = Float(min(2000, max(12, value)))
        let ratio = Float(image.frame.width / max(1, image.frame.height))
        update {
            if isWidth {
                $0.width = dimension
                if $0.lock_aspect != 0 { $0.height = dimension / ratio }
            } else {
                $0.height = dimension
                if $0.lock_aspect != 0 { $0.width = dimension * ratio }
            }
        }
    }

    private func move(x: Double? = nil, y: Double? = nil) {
        guard let image = engine.selectedImage else { return }
        update {
            if let x { $0.x = Float(min(2000, max(-2000, x))) }
            if let y { $0.y = Float(min(2000, max(0, Double($0.y) + y - image.frame.minY))) }
        }
    }

    private func crop(_ edge: Int, _ percent: Double) {
        guard let image = engine.selectedImage else { return }
        update { options in
            var insets = [options.crop_x, 1 - options.crop_x - options.crop_width,
                          options.crop_y, 1 - options.crop_y - options.crop_height]
            insets[edge] = min(0.95 - insets[edge ^ 1], max(0, Float(percent / 100)))
            options.crop_x = insets[0]
            options.crop_y = insets[2]
            options.crop_width = 1 - insets[0] - insets[1]
            options.crop_height = 1 - insets[2] - insets[3]
            adjustCropAspect(&options, for: image.resource)
        }
    }

    private func adjustCropAspect(_ options: inout CWImageOptions, for resource: String) {
        if options.lock_aspect != 0, let asset = engine.imageAsset(resource) {
            options.height = options.width * options.crop_height / (Float(asset.aspect) * options.crop_width)
        }
    }
}
