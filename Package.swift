// swift-tools-version: 6.0
import PackageDescription

let package = Package(
    name: "CWordProcessor",
    platforms: [.macOS(.v14)],
    products: [
        .executable(name: "CWordMac", targets: ["CWordMac"])
    ],
    targets: [
        .target(
            name: "CWordCore",
            path: "core",
            sources: ["src"],
            publicHeadersPath: "include",
            cSettings: [.headerSearchPath("include")]
        ),
        .executableTarget(
            name: "CWordMac",
            dependencies: ["CWordCore"],
            path: "apps/macos",
            resources: [.process("Resources")]
        )
    ]
)
