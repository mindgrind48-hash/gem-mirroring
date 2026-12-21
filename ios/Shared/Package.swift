// swift-tools-version: 6.0
import PackageDescription

let package = Package(
    name: "GemMirroringProtocol",
    platforms: [
        .iOS(.v17),
        .macOS(.v14)
    ],
    products: [
        .library(
            name: "GemMirroringProtocol",
            targets: ["GemMirroringProtocol"]
        )
    ],
    targets: [
        .target(
            name: "GemMirroringProtocol",
            path: "Sources/GemMirroringProtocol"
        ),
        .testTarget(
            name: "GemMirroringProtocolTests",
            dependencies: ["GemMirroringProtocol"],
            path: "Tests/GemMirroringProtocolTests"
        )
    ]
)
