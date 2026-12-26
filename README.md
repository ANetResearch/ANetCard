<!-- GitHub renders a single README per repository. Keep README.md and README.zh-CN.md in step. -->
<p align="right">
  <strong>English</strong> | <a href="./README.zh-CN.md" hreflang="zh-CN">简体中文</a>
</p>

<p align="center">
  <img src="assets/readme/banner.jpg" alt="ANet Card" width="100%">
</p>

<p align="center">
  <strong>A pocket entry point to ANet, the agent network.</strong>
</p>

<p align="center">
  <a href="https://github.com/ANetResearch/ANetCard/releases"><img alt="Firmware 0.6.2" src="https://img.shields.io/badge/firmware-0.6.2-E93024?style=flat-square"></a>
  <a href="https://anetresearch.github.io/ANetCard/flash.html"><img alt="Web flasher" src="https://img.shields.io/badge/web%20flasher-Chrome%20%7C%20Edge-0D0D0F?style=flat-square"></a>
  <a href="docs/index.rst"><img alt="Documentation" src="https://img.shields.io/badge/docs-Sphinx-0D0D0F?style=flat-square"></a>
  <a href="https://anetresearch.github.io/ANetCard/"><img alt="Project site" src="https://img.shields.io/badge/site-GitHub%20Pages-0D0D0F?style=flat-square"></a>
  <img alt="ESP32-C6, ESP-IDF 6.1" src="https://img.shields.io/badge/ESP32--C6-ESP--IDF%206.1-3A3F47?style=flat-square">
</p>

<p align="center">
  <a href="https://anetresearch.github.io/ANetCard/flash.html">Web flasher</a> ·
  <a href="#quick-start">Quick start</a> ·
  <a href="#architecture">Architecture</a> ·
  <a href="#documentation">Documentation</a> ·
  <a href="https://github.com/ANetResearch/ANetCard/releases">Releases</a>
</p>

# ANet Card

**ANet Card** is a pocket device that serves as a personal entry point to [ANet](https://github.com/ANetResearch/ANet), an agent network. Built on the HiYaKa ESP32-C6 board in C/C++ on ESP-IDF 6.1, it operates as a light ANet node with its own on-device identity. It answers spoken questions, keeps spoken to-dos and reminders, records silently with transcription and a summary afterwards, and exchanges end-to-end sealed text and voice messages with other cards. On the local network it pairs with **ANet Local**, a macOS menu-bar app that turns the user's own Mac into a personal capability node and gateway for the card.

## Latest news

- **2026-12-27** · In development on branch `wp/s3`: **Memory**. The card keeps what is worth remembering, sealed on its own flash, and hands it to an AI tool on the computer after a key press (MCP server in `tools/context`). See [docs/context.rst](docs/context.rst).
- **2026-12-26** · In development on branch `wp/s3`: the firmware on the **ESP32-S3** for the coming YaKa v4.0 board, with ten games and a player for Game Boy, Game Boy Color and Game Boy Advance game files from the TF card (based on [mGBA](https://github.com/mgba-emu/mgba); no games included). See [docs/s3.rst](docs/s3.rst), [docs/games.rst](docs/games.rst) and [docs/cartridges.rst](docs/cartridges.rst).
- **2026-12-13** · Firmware **0.6.2**: fixes the lock-page restart of 0.6.0 (about once in 50 minutes) and the watchdog warning during full TLS handshakes; the card accepts the new delivery-grant keys of ANet connectivity v2.
- **2026-12-12** · Firmware **0.6.0**: requests that arrive during quiet hours are kept without a sound or the screen, and free-text questions from agents are answered by voice on the card; the card declares its ANet Inbox features to the local core, and ANet Local 0.3.3 registers them with ANet Inbox.
- **2026-12-09** · Firmware **0.5.0**: approval and notice pages for agent requests from ANet Inbox, with wake-up over the local network; standby levels and alarm clocks; a card-to-card nearby link without Wi-Fi; large type for answers and conversations; about 30 KB more free memory, an operating mode setting, and hub sessions resumed between fetch cycles. Cards updated over the air from 0.4 keep the 0.4 partition layout; one full install with the web flasher adds the large type. See [docs/memory.rst](docs/memory.rst) and [docs/ota.rst](docs/ota.rst).
- **2026-12-07** · Firmware **0.4.2**: firmware is served from a mainland mirror at [agentnetwork.org.cn/card](https://agentnetwork.org.cn/card/) first, with GitHub Pages as fallback, for both the web flasher and over-the-air updates; interrupted downloads resume. See [docs/ota.rst](docs/ota.rst).
- **2026-12-06** · Firmware **0.4.1**: signed over-the-air updates with automatic rollback, a browser-based [web flasher](https://anetresearch.github.io/ANetCard/flash.html), and a separate hardware check image. See [docs/ota.rst](docs/ota.rst).
- **2026-12-06** · Card-to-card text and voice messages through the ANet hub, with signed delivery receipts; contacts are added in person. See [docs/card-protocol.rst](docs/card-protocol.rst).
- **2026-12-05** · Product firmware 0.3.0: lock screen and home, hold-to-talk voice, silent recording with summaries, to-dos and reminders. See [docs/product.rst](docs/product.rst).
- **2026-12-05** · Hardware check firmware 0.2.0: guided module checks and a stress benchmark. See [docs/hardware-check.rst](docs/hardware-check.rst).

## When to use ANet Card

- **Voice away from a desk.** Hold A to talk or tap A to ask; the card answers in speech, keeps spoken to-dos and reminders, and records silently to the TF card for transcription and a summary afterwards.
- **Direct card-to-card messaging.** Text, quick phrases and voice messages are exchanged with up to 32 contacts verified in person; messages from anyone else are rejected.
- **The user's own Mac as the back end.** Pairing with ANet Local syncs settings, contacts and the home layout, and serves voice turns from a machine the user controls.
- **Installation and recovery from a browser.** The product or hardware check firmware is written from desktop Chrome or Edge, with no tools to install.
- **Incoming inspection and diagnostics.** The hardware check firmware runs automatic, guided and stress tests, with every result also printed on the serial port.

## Key capabilities

| Capability | What it does | Why it matters |
|---|---|---|
| **Voice** | Hold-to-talk and tap-to-ask questions answered in speech; spoken to-dos and reminders; silent recording to the TF card with transcription and a summary afterwards. | Every frequent action works one-handed with the screen off; the screen is for confirming and reading. |
| **Card-to-card messages** | Text, quick phrases and voice messages relayed through the ANet hub, sealed end to end, with signed delivery receipts; undelivered messages are retried. | Message content is protected in transit, and the sender knows when a message has arrived. |
| **Contacts in person** | Two cards on the same network discover each other and show the same four-digit code; both users confirm. Up to 32 contacts. | A card accepts tasks and messages only from its contacts and its owner's own node. |
| **ANet identity** | Each card generates its own ANet identity (AID) on first boot. The `anetlite` light node (Ed25519, X25519) seals tasks and uses the hub mailbox. | The private key never leaves the card. |
| **ANet Local** | A macOS menu-bar app that pairs with the card (six-digit code), acts as its gateway on the local network, syncs name, home layout, quick phrases, settings and contacts, and serves capabilities such as `voice.turn/1`. | Personal services run on hardware the user controls. |
| **Signed OTA updates** | A/B application partitions. Every image carries an ECDSA P-256 signature (Secure Boot V2 signature block) that the card verifies before switching; a new version must pass a self-check or the card returns to the previous one. | An image signed with another key is never installed over the network, and a failed update rolls back on its own. Settings, contacts, messages and identity are kept. |
| **Web flasher** | Writes the product or hardware check image from desktop Chrome or Edge over Web Serial (esptool-js 0.7.1, served with the site): SHA-256 per file, MD5 per partition, identical partitions skipped, every written partition verified. | No tools to install. The NVS and store partitions are never written. |
| **Hardware check firmware** | Automatic checks (I²C bus, battery, IMU, NFC controller, audio codecs, TF card, Wi-Fi), guided checks (display, buttons, vibration, lights, speaker, microphones, motion), a 35-second stress benchmark and a per-module view. | Repeatable incoming inspection and fault diagnosis, with results on screen and on the serial port. |

## Architecture

<p align="center">
  <img src="assets/readme/architecture.svg" alt="ANet Card architecture: the card talks to ANet Local on the user's Mac over the local network, to other cards through the ANet hub, and receives updates from ANet Local or GitHub Pages" width="100%">
</p>

ANet Card runs ESP-IDF 6.1 firmware on an ESP32-C6 and acts as a light ANet node whose private key never leaves the device. On the local network it pairs with ANet Local on the user's Mac and sends signed requests to sync its state or to use the Mac's services, such as voice turns. Between cards, messages are sealed end to end and relayed through the ANet hub mailbox with signed delivery receipts; a card accepts them only from confirmed contacts and its owner's node. Updates come from ANet Local first and otherwise from the project's HTTPS update source on GitHub Pages; the web flasher writes over USB.

Details: [card network protocol](docs/card-protocol.rst) · [ANet Local](docs/anet-local.rst) · [service split](docs/services.rst) · [firmware structure](docs/architecture.rst).

## Quick start

### Option A: Web flasher (recommended)

1. Open the **[web flasher](https://agentnetwork.org.cn/card/)** (mirror: [GitHub Pages](https://anetresearch.github.io/ANetCard/flash.html)) in desktop Chrome or Microsoft Edge.
2. Connect the card with a USB data cable. On macOS the CH34x serial driver may be required ([docs/bringup.rst](docs/bringup.rst)).
3. Choose the product firmware (应用固件) or the hardware check firmware (硬件检测固件), then select **连接卡片并刷写** (connect and flash).

The flasher checks every file against the release manifest (SHA-256), skips partitions that already match (MD5), verifies each written partition and restarts the card. It never writes the NVS or store partitions: settings, Wi-Fi networks, contacts, messages and the card's identity are kept.

### Option B: esptool

With the files of a [release](https://github.com/ANetResearch/ANetCard/releases) in the current directory:

```sh
esptool --chip esp32c6 --baud 460800 write-flash \
  0x0 bootloader.bin  0x8000 partition-table.bin  0x10000 ota_data_initial.bin \
  0x20000 anet-card-app-0.6.2.bin \
  0x7b0000 bootanim.bin  0x870000 pagerfont.bin  0xb60000 uianim.bin  0xc20000 readfont.bin
```

For the hardware check firmware, write `anet-card-health-0.6.2.bin` at `0x20000` instead. The offsets are listed in the release's `flash.json` ([docs/ota.rst](docs/ota.rst)).

### Option C: Build from source

Requirements: Docker (the build runs in a pinned ESP-IDF 6.1 container) and an image signing key.

```sh
git clone https://github.com/ANetResearch/ANetCard.git
cd ANetCard

# Every image is signed (ECDSA P-256). tools/build.sh reads the key from
# ~/.config/anetcard/signing/ota-signing-key.pem, or from $ANETCARD_SIGNING_DIR.
mkdir -p ~/.config/anetcard/signing
espsecure generate-signing-key --version 2 --scheme ecdsa256 ~/.config/anetcard/signing/ota-signing-key.pem
chmod 600 ~/.config/anetcard/signing/ota-signing-key.pem

tools/build.sh                              # product firmware        -> build/firmware
ANETCARD_VARIANT=health tools/build.sh      # hardware check firmware -> build/health
tools/release_firmware.sh                   # both images, manifests and the Pages mirror
```

- **Signing key.** The key never enters the repository, logs or documentation; keep an offline backup. A card installs an over-the-air update only when it is signed with the same key as the firmware it runs. Serial and web flashing do not check the signature, so a card can always be moved to a new key by flashing it.
- **Assets.** `python3 tools/gen_assets.py` regenerates the display assets and the reading-font partition (`build/readfont.bin`); the display assets only change with brand assets or fonts. The boot and interface animation packs (`build/bootanim.bin`, `build/uianim.bin`) come from `tools/make_bootanim.py` and `tools/make_uianim.py` ([docs/boot-animation.rst](docs/boot-animation.rst)). A release contains all asset partitions.
- **Flashing a build.** `tools/flash_remote.sh` copies the build to a Mac attached to the board over SSH, flashes it and captures the boot log (`ANETCARD_HOST`, `ANETCARD_PORT`; `ANETCARD_VARIANT=health` for the hardware check firmware). See [docs/bringup.rst](docs/bringup.rst).
- **Releases.** `tools/release_firmware.sh --publish` also creates the GitHub Release `v<version>`. Publishing the site (`tools/publish_site.sh`) is a separate step.
- **Configuration.** The MiniMax key and Wi-Fi credentials are written to the card's NVS over the serial console only and never enter the repository ([docs/product.rst](docs/product.rst), section 配置).

## Hardware

ANet Card runs on the HiYaKa ESP32-C6 board ([ChatChatTech/yaka](https://github.com/ChatChatTech/yaka)).

| Component | Part |
|---|---|
| SoC | ESP32-C6 (RISC-V, 2.4 GHz Wi-Fi), about 450 KB internal RAM, no PSRAM |
| Flash | 16 MB |
| Display | 320 × 172 colour display behind rounded glass |
| Audio | ES8311 codec and speaker; ES7210 dual microphones |
| Motion | QMI8658A IMU |
| NFC | PN532 controller |
| Storage | TF (microSD) card slot |
| Feedback | status light, chain of five LEDs, vibration motor |
| Input | eight buttons: direction pad, A, B, Start, Select |
| Power and USB | battery; USB serial through a CH34x bridge |

NFC tap-to-exchange between cards is not available on current boards; contacts are added over the local network ([docs/interaction.rst](docs/interaction.rst)).

## Repository layout

| Path | Contents |
|---|---|
| `firmware/` | ESP-IDF 6.1 project (ESP32-C6, 16 MiB flash, no PSRAM) |
| `firmware/main/` | Application, interface and module drivers |
| `firmware/components/anetlite/` | ANet light node: identity, hub mailbox, sealed tasks |
| `firmware/components/hiyaka_board/` | Board support from the ChatChatTech/yaka `mGBA` branch (MIT; provenance in `NOTICE.md`) |
| `firmware/components/esp_codec_dev/` | Espressif esp_codec_dev 1.6.2 (Apache 2.0) |
| `firmware/components/pn532/` | jef-sure/pn532 0.8.2 NFC driver (MIT, vendored) |
| `apps/anet-local/` | ANet Local, the macOS menu-bar app |
| `assets/` | ANet brand assets (smiley, Agent Network logo, colours), Archivo font (OFL), README artwork |
| `tools/` | Build, release, flashing, asset and animation tools |
| `tools/brand/` | ANet brand letterform scripts; ANet Card wordmark and mark |
| `site/` | Project site: web flasher, product design, interaction prototype |
| `docs/` | Sphinx documentation (Read the Docs layout) |
| `upstream/` | Local reference checkouts (yaka, ANet, brand pages); not part of the repository |

## Documentation

The documentation is written in Chinese and built with Sphinx in the Read the Docs layout (`.readthedocs.yaml`).

| Topic | Document |
|---|---|
| Product firmware: interaction, voice, recording, power, memory | [docs/product.rst](docs/product.rst) |
| Firmware updates and web flashing | [docs/ota.rst](docs/ota.rst) |
| Hardware check firmware | [docs/hardware-check.rst](docs/hardware-check.rst) |
| Stress benchmark | [docs/benchmark.rst](docs/benchmark.rst) |
| Bring-up and the build-to-board link | [docs/bringup.rst](docs/bringup.rst) |
| Interaction design | [docs/interaction.rst](docs/interaction.rst) |
| Card network protocol | [docs/card-protocol.rst](docs/card-protocol.rst) |
| ANet Local | [docs/anet-local.rst](docs/anet-local.rst) |
| ANet access | [docs/anet.rst](docs/anet.rst) |
| Service split: thin terminal and ANet services | [docs/services.rst](docs/services.rst) |
| Firmware structure | [docs/architecture.rst](docs/architecture.rst) |
| Boot animation | [docs/boot-animation.rst](docs/boot-animation.rst) |
| Brand | [docs/brand.rst](docs/brand.rst) |

The [project site](https://anetresearch.github.io/ANetCard/) presents the boot animations, smiley status animations, ANet Card marks, the product design and the two-card interaction prototype; [docs/brand.rst](docs/brand.rst) describes how they are generated and published.

To build the HTML locally:

```sh
python3 -m pip install -r docs/requirements.txt
sphinx-build -W docs docs/_build/html
```

## Contributing

Issues and pull requests are welcome. The licence of new code has not been decided yet, so please open an issue to discuss substantial changes before starting work.

- Build both images (`tools/build.sh` and `ANETCARD_VARIANT=health tools/build.sh`) before submitting.
- Changes to drivers or scheduling should be checked on a board with the hardware check firmware and compared with the stress benchmark ([docs/benchmark.rst](docs/benchmark.rst)).
- Keep `docs/` in step with the code; the documentation build treats warnings as errors.
- Signing keys, service keys and Wi-Fi credentials never enter the repository.

## Acknowledgements and notices

- Board support in `firmware/components/hiyaka_board/` is imported from the HiYaKa repository [ChatChatTech/yaka](https://github.com/ChatChatTech/yaka) (branch `mGBA`, release `mgba-v0.2.0-preview`); provenance and changes are recorded in [`NOTICE.md`](firmware/components/hiyaka_board/NOTICE.md).
- [esp_codec_dev](https://components.espressif.com/components/espressif/esp_codec_dev) 1.6.2 by Espressif.
- [jef-sure/pn532](https://components.espressif.com/components/jef-sure/pn532) 0.8.2, vendored unmodified.
- [Monocypher](https://monocypher.org) 4.0.2 (BSD-2-Clause or CC0), vendored in `anetlite`.
- [esptool-js](https://github.com/espressif/esptool-js) 0.7.1 (Apache-2.0), served with the web flasher.
- The interface follows the interaction language of [lilt](https://github.com/chhongzh/lilt).

**Licence.** The licence of the new ANet Card code is undecided. `firmware/components/hiyaka_board/` remains under MIT, `firmware/components/esp_codec_dev/` under Apache 2.0, and the Archivo font under SIL OFL 1.1. Use of the ANet logo and brand assets follows the ANet brand guidelines.
