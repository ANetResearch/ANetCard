// swift-tools-version: 6.0
// ANet Local: a menu-bar app that serves personal capabilities (models,
// storage, memory, speech) to the user's ANet Cards and, by choice, to other
// ANet users, through the standard anet node.
import PackageDescription

let package = Package(
    name: "ANetLocal",
    platforms: [.macOS("14.0")],
    products: [
        .executable(name: "ANetLocal", targets: ["ANetLocal"]),
        .executable(name: "anet-local-tool", targets: ["anet-local-tool"]),
    ],
    dependencies: [
        // The phone's client package; only the integration tests use it.
        .package(path: "../anet-local-client"),
    ],
    targets: [
        .target(
            name: "ANetLocalCore",
            path: "Sources/ANetLocalCore",
            swiftSettings: [.swiftLanguageMode(.v5)],
            linkerSettings: [.linkedLibrary("sqlite3")]
        ),
        .executableTarget(
            name: "ANetLocal",
            dependencies: ["ANetLocalCore"],
            path: "Sources/ANetLocal",
            swiftSettings: [.swiftLanguageMode(.v5)]
        ),
        .executableTarget(
            name: "anet-local-tool",
            dependencies: ["ANetLocalCore"],
            path: "Sources/anet-local-tool",
            swiftSettings: [.swiftLanguageMode(.v5)]
        ),
        .testTarget(
            name: "ANetLocalCoreTests",
            dependencies: ["ANetLocalCore"],
            path: "Tests/ANetLocalCoreTests",
            swiftSettings: [.swiftLanguageMode(.v5)]
        ),
        // ANetLocalClient against an in-process gateway with a temporary store.
        .testTarget(
            name: "ClientIntegrationTests",
            dependencies: ["ANetLocalCore", .product(name: "ANetLocalClient", package: "anet-local-client")],
            path: "Tests/ClientIntegrationTests",
            swiftSettings: [.swiftLanguageMode(.v5)]
        ),
    ]
)
