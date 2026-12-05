// swift-tools-version: 6.0
import PackageDescription

let package = Package(
    name: "ChantFlow",
    platforms: [.macOS(.v14)],
    products: [
        .executable(name: "ChantFlow", targets: ["ChantFlow"])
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
            name: "ChantFlow",
            dependencies: ["CWordCore"],
            path: "apps/macos",
            exclude: ["ChantFlow.icon"],
            resources: [.process("Resources")]
        )
    ]
)
