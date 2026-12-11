// swift-tools-version: 6.0
// Root manifest of the ANet Card repository. It exposes one library,
// ANetLocalClient, so that an app (ANetHi) can add this repository by URL:
//
//   .package(url: "https://github.com/ANetResearch/ANetCard.git", branch: "main")
//
// The package itself, with its tests and README, lives in
// apps/anet-local-client; this file only points at its sources. The firmware,
// ANet Local (apps/anet-local) and the site are not Swift package products.
import PackageDescription

let package = Package(
    name: "ANetCard",
    platforms: [.iOS(.v17), .macOS(.v14)],
    products: [
        .library(name: "ANetLocalClient", targets: ["ANetLocalClient"]),
    ],
    targets: [
        .target(
            name: "ANetLocalClient",
            path: "apps/anet-local-client/Sources/ANetLocalClient"
        ),
    ],
    swiftLanguageModes: [.v6]
)
