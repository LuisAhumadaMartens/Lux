// swift-tools-version: 6.0
import PackageDescription

let package = Package(
    name: "LuxConsumer",
    platforms: [
        .iOS(.v17),
        .tvOS(.v17)
    ],
    products: [
        .library(name: "LuxConsumer", targets: ["LuxConsumer"]),
        .library(name: "LuxPlayerUI", targets: ["LuxPlayerUI"])
    ],
    dependencies: [],
    targets: [
        .binaryTarget(name: "Lux", path: "Frameworks/Lux.xcframework"),
        .binaryTarget(name: "LuxConformance", path: "Frameworks/LuxConformance.xcframework"),
        .target(name: "LuxConsumer", dependencies: ["Lux"]),
        .target(name: "LuxPlayerUI", dependencies: ["LuxConsumer", "Lux"]),
        .testTarget(
            name: "LuxConsumerTests",
            dependencies: ["LuxConsumer", "LuxPlayerUI", "Lux", "LuxConformance"],
            resources: [.process("Resources")]
        )
    ]
)
