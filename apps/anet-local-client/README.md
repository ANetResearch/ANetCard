# ANetLocalClient

A Swift package with which an iOS or macOS app calls the services of ANet Local on the owner's computer:
pairing with a one-time pairing offer (QR code), discovery of the computer on the local network, signed calls
to every capability, streamed voice and text turns, and a remote path through ANet that the app supplies.

* iOS 17 or macOS 14 or later; Swift 6 language mode with complete concurrency checking.
* Apple frameworks only: Foundation, Network, CryptoKit, Security.
* ANet Local 0.2.1 or later on the computer.
* Protocol references: `docs/card-protocol.rst` (handshake, signatures, frames) and `docs/local-core-api.rst`
  (pairing offers) in this repository.

## Adding the package

**By path** (a checkout of this repository next to the app):

```swift
dependencies: [.package(path: "../ANetCard/apps/anet-local-client")],
targets: [.target(name: "ANetHi", dependencies: [.product(name: "ANetLocalClient", package: "anet-local-client")])]
```

In Xcode: File > Add Package Dependencies > Add Local, and select `apps/anet-local-client`.

**By repository URL**: the root of this repository has a manifest (`Package.swift`) that exposes this
library, so the repository can be added directly:

```swift
dependencies: [.package(url: "https://github.com/ANetResearch/ANetCard.git", branch: "main")],
targets: [.target(name: "ANetHi", dependencies: [.product(name: "ANetLocalClient", package: "ANetCard")])]
```

In Xcode: File > Add Package Dependencies, enter the repository URL, and choose the product `ANetLocalClient`.
The root manifest points at the sources in `apps/anet-local-client`; the tests are run from that directory
(`swift test`).

## Integration steps in ANetHi

1. **Info.plist**
   * `NSLocalNetworkUsageDescription`: why the app uses the local network (it reaches the owner's computer).
   * `NSBonjourServices`: `["_anet-gw._tcp"]`. Without it, iOS returns no Bonjour results; the addresses in the
     pairing offer still work.
   * `NSCameraUsageDescription`: for scanning the pairing QR code.
   * No App Transport Security exception is needed: the package connects with the Network framework, to which
     ATS does not apply.
2. **QR scanning**: read the code with VisionKit (`DataScannerViewController`) or AVFoundation, and pass the text
   (`anet-local://pair?…`) to `pair(uri:)`. The app may also register the `anet-local` URL scheme.
   The first connection to the local network makes iOS ask for permission; until the user allows it, `pair`
   fails with `unreachable`. Ask again after the user has answered (the offer stays valid until it expires), or
   prompt for the permission before showing the scanner.
3. **The device's AID**: pass the AID of the app's own ANet node as `deviceAID` when pairing. The computer puts it
   on its node's allow list; the remote path depends on it.
   ANet Local 0.3.2 also adds the device to the computer's ANet Inbox with the same code when the offer names one
   (`PairingOffer.inbox`, from the parameters `ia`, `in` and `ic`). `PairedComputer.inbox` holds what the
   confirmation said: the Inbox's AID, name and contract, and `member`, true when the device is now in the Inbox's
   device group. Only a device that passed its AID and reads `member == true` uses the Inbox without pairing with it
   separately. An offer without these parameters pairs as before.
4. **Remote transport**: implement `RemoteTransport` with the app's ANet node (an `anet.delegate/1` task to the
   computer's node AID, returning the deliverable's `evidence.observed_state`). Without one, calls work on the
   local network only.
5. **Keychain**: the pairing is stored with `KeychainCredentialStore` (generic password, available after first
   unlock, this device only). Pass `accessGroup` to share it with app extensions; tests use `MemoryCredentialStore`.
6. **Errors**: `revoked` means the owner removed the phone on the computer (offer to pair again); `rateLimited`
   carries `retryAfter`; `notAllowed` and `grantExpired` mean the service is not open to the phone;
   `unreachable` means neither path is available.

## Example

```swift
import ANetLocalClient
import AVFoundation

let client = ANetLocalClient(remote: HubTransport(node: node))   // the remote transport is optional

// 1. Pair, with the text of the scanned QR code.
func pair(scanned text: String) async throws {
    let computer = try await client.pair(uri: text, deviceName: "iPhone", deviceAID: node.aid)
    print("Paired with \(computer.computerName) as \(computer.deviceID)")
}

// 2. Ask the owner's chat model.
func ask() async {
    do {
        let reply = try await client.chat("明天上午有什么安排？")
        print(reply.text)
    } catch ANetLocalError.rateLimited(let seconds, _) {
        print("Try again in \(seconds) s")
    } catch ANetLocalError.revoked {
        print("Pair this phone again")
    } catch {
        print(error.localizedDescription)
    }
}

// 3. A voice turn: audio is sent while it is recorded; sentences and speech come back as they are ready.
final class Microphone {
    private let engine = AVAudioEngine()
    private let format = AVAudioFormat(commonFormat: .pcmFormatInt16, sampleRate: 16000, channels: 1, interleaved: true)!

    /// 16 kHz mono 16-bit PCM until `stop()`.
    func start() throws -> AsyncStream<Data> {
        let (stream, feed) = AsyncStream<Data>.makeStream()
        let input = engine.inputNode
        let converter = AVAudioConverter(from: input.outputFormat(forBus: 0), to: format)!
        input.installTap(onBus: 0, bufferSize: 1600, format: input.outputFormat(forBus: 0)) { buffer, _ in
            let ratio = 16000 / buffer.format.sampleRate
            let out = AVAudioPCMBuffer(pcmFormat: self.format, frameCapacity: AVAudioFrameCount(Double(buffer.frameLength) * ratio) + 16)!
            var given = false
            _ = converter.convert(to: out, error: nil) { _, status in
                if given { status.pointee = .noDataNow; return nil }
                given = true
                status.pointee = .haveData
                return buffer
            }
            feed.yield(Data(bytes: out.int16ChannelData![0], count: Int(out.frameLength) * 2))
        }
        try engine.start()
        self.feed = feed
        return stream
    }

    func stop() {
        engine.inputNode.removeTap(onBus: 0)
        engine.stop()
        feed?.finish()
    }
    private var feed: AsyncStream<Data>.Continuation?
}

func talk(microphone: Microphone, speaker: Speaker) async throws {
    let audio = try microphone.start()          // stop() when the user releases the button
    for try await event in client.voiceTurn(audio: .pcm16(audio), options: TurnOptions(readout: true, session: "today")) {
        switch event {
        case .transcript(let text): print("Heard:", text)
        case .sentence(_, let text): print(text)
        case .audio(_, let pcm16): speaker.enqueue(pcm16)   // 16 kHz mono Int16
        case .todo(let todo): print("To-do:", todo.title, todo.due as Any)
        case .done(let summary): print("Done via \(summary.path)")
        default: break
        }
    }
}
```

`textTurn(_:options:)` works the same way without audio input. Cancelling the task that iterates a turn ends
the turn on the computer.

A remote transport, in outline:

```swift
struct HubTransport: RemoteTransport {
    let node: MyANetNode

    func invoke(capability: String, on aid: String, args: JSONValue, files: [ANetFile], timeout: TimeInterval) async throws -> Data {
        let result = try await node.delegate(capability: capability, to: aid, args: try args.encoded(), files: files, timeout: timeout)
        guard result.status == "done" else {
            throw ANetLocalError(remoteReason: result.reason, detail: result.message, retryAfter: result.retryAfter)
        }
        return Data(result.observedState.utf8)
    }

    func isAvailable() async -> Bool { await node.isRegistered }
}
```

## Public API

| Area | API |
| --- | --- |
| Pairing | `PairingOffer(uri:)`, `pair(uri:deviceName:deviceAID:)`, `pair(offer:deviceName:deviceAID:preferredDeviceID:)`, `pairedComputer()`, `isPaired()`, `unpair(notifyComputer:)`, `PairingOffer.isValidAID(_:)` |
| ANet Inbox (0.3.2) | `PairingOffer.inbox`, `OfferedInbox`, `PairedComputer.inbox`, `PairedInbox` |
| Paths | `Configuration` (`path`, `useBonjour`, time-outs), `reachability(refresh:)`, `setRemoteTransport(_:)`, `RemoteTransport`, `GatewayPath` |
| Calls | `call(capability:args:files:timeout:)`, `chat`, `summarize`, `understandImages`, `transcribe(wav:)`, `synthesize`, `classifyIntent`, `embed`, `remember`, `recall`, `putBlob`, `getBlob` |
| Turns | `voiceTurn(audio:options:)`, `textTurn(_:options:)`, `TurnEvent`, `TurnOptions`, `VoiceInput`, `FrameDecoder`, `AudioCodec` |
| Errors | `ANetLocalError` with `code` (the gateway's code) and `retryAfter` |
| Storage | `CredentialStore`, `KeychainCredentialStore`, `MemoryCredentialStore` |
| Signing | `RequestSigning.signature(…)`, `RequestSigning.headers(…)` |

The package does not log. It never writes the request secret, the offer's secret or message contents to any
output; `PairingOffer.description` leaves the secret out.

## Tests

```sh
swift test
```

The unit tests cover signing (vectors computed independently and shared with the gateway's tests), offer
parsing (with and without the ANet Inbox parameters), the Inbox in a confirmation answer, error mapping, frame and event decoding and the HTTP reader. The integration tests in
`apps/anet-local` (`ClientIntegrationTests`) run this package against an in-process gateway built from
`ANetLocalCore`: pairing, calls, limits, refusals, revocation, unpairing and the remote fallback.
