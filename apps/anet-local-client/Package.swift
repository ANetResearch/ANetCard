// swift-tools-version: 6.0
// ANetLocalClient: the client of ANet Local for the owner's phone (ANetHi)
// and other Apple devices. Pairs with a pairing offer (QR code), finds the
// computer on the local network, calls its services with signed requests,
// and falls back to a remote transport that the app supplies.
// Apple frameworks only (Foundation, Network, CryptoKit, Security).
import PackageDescription

let package = Package(
    name: "ANetLocalClient",
    platforms: [.iOS(.v17), .macOS(.v14)],
    products: [
        .library(name: "ANetLocalClient", targets: ["ANetLocalClient"]),
    ],
    targets: [
        .target(
            name: "ANetLocalClient",
            path: "Sources/ANetLocalClient"
        ),
        .testTarget(
            name: "ANetLocalClientTests",
            dependencies: ["ANetLocalClient"],
            path: "Tests/ANetLocalClientTests"
        ),
    ],
    swiftLanguageModes: [.v6]
)
