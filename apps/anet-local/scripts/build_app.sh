#!/bin/sh
# Builds "ANet Local.app" on a Mac: release binaries, the web UI, icons,
# Info.plist and a code signature (scripts/sign_app.sh). The same bundle is
# the menu-bar application (for development) and, started with --background,
# the core inside ANet One; the system shows it as "ANet One Core"
# (CFBundleDisplayName), with the bundle identifier of ANet Local.
#
#   scripts/build_app.sh [--install] [--zip] [--keychain PATH] [--identity ID] [--ad-hoc]
#
#   --install       also copies the app to /Applications
#   --zip           also writes build/ANet-Local-<version>.zip (ditto, for notarytool or another bundle)
#   --keychain PATH keychain that holds the signing identity (same as ANETLOCAL_KEYCHAIN); from an
#                   SSH session use a dedicated build keychain: the login keychain is locked there
#   --identity ID   signing identity, a name or SHA-1 hash (same as ANETLOCAL_IDENTITY)
#   --ad-hoc        ad hoc signature (same as ANETLOCAL_IDENTITY=-)
#
# Environment:
#   ANETLOCAL_IDENTITY                signing identity; default: the single "Developer ID Application"
#                                     identity of the keychain given with --keychain, otherwise the
#                                     first "Apple Development" identity, otherwise ad hoc ("-")
#   ANETLOCAL_KEYCHAIN                as --keychain
#   ANETLOCAL_KEYCHAIN_PASSWORD_FILE  a file (mode 600) whose first line unlocks that keychain; it is
#                                     read by sign_app.sh and never printed
#   ANETLOCAL_SKIP_SIGN=1             build without signing (see scripts/sign_in_session.sh)
#
# A Developer ID identity gives a distribution build: hardened runtime, a secure timestamp,
# Resources/ANetLocal.entitlements, nested code signed first and no --deep, so that the app
# can be notarised on its own or inside another application's bundle (ANet One).
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"

sign_args=""
while [ "$#" -gt 0 ]; do
    case "$1" in
        --install) sign_args="$sign_args --install" ;;
        --zip) sign_args="$sign_args --zip" ;;
        --keychain)
            [ "$#" -ge 2 ] || { echo "build_app: --keychain needs a path" >&2; exit 2; }
            ANETLOCAL_KEYCHAIN=$2; export ANETLOCAL_KEYCHAIN; shift ;;
        --identity)
            [ "$#" -ge 2 ] || { echo "build_app: --identity needs a value" >&2; exit 2; }
            ANETLOCAL_IDENTITY=$2; export ANETLOCAL_IDENTITY; shift ;;
        --ad-hoc | --adhoc) ANETLOCAL_IDENTITY=-; export ANETLOCAL_IDENTITY ;;
        -h | --help) sed -n '2,28p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "build_app: unknown argument $1 (see --help)" >&2; exit 2 ;;
    esac
    shift
done

version=$(sed -n 's/.*static let version = "\(.*\)".*/\1/p' Sources/ANetLocalCore/Engine.swift)
build=$(date +%Y%m%d%H%M)

swift build -c release --product ANetLocal
swift build -c release --product anet-local-tool
bin=$(swift build -c release --show-bin-path)

app="$root/build/ANet Local.app"
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/bin" "$app/Contents/Resources/brand"
cp "$bin/ANetLocal" "$app/Contents/MacOS/ANetLocal"
cp "$bin/anet-local-tool" "$app/Contents/Resources/bin/anet-local-tool"
if [ -f ui/dist/index.html ]; then
    cp -R ui/dist "$app/Contents/Resources/ui"
else
    echo "build_app: ui/dist is missing; the app will show an empty page" >&2
fi
cp Resources/brand/anet-local-menubar-template.svg "$app/Contents/Resources/StatusIcon.svg"
cp Resources/brand/anet-smiley-dark.svg Resources/brand/anet-smiley-light.svg Resources/brand/agent-network-logo.svg \
   "$app/Contents/Resources/brand/"
[ -f Resources/intent-model.json ] && cp Resources/intent-model.json "$app/Contents/Resources/intent-model.json"

rm -rf build/AppIcon.iconset
swift scripts/render_icon.swift Resources/brand/anet-smiley-dark.svg build/AppIcon.iconset
iconutil -c icns build/AppIcon.iconset -o "$app/Contents/Resources/AppIcon.icns"

cat > "$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleDevelopmentRegion</key><string>zh_CN</string>
    <key>CFBundleExecutable</key><string>ANetLocal</string>
    <key>CFBundleIconFile</key><string>AppIcon</string>
    <key>CFBundleIdentifier</key><string>cn.org.agentnetwork.anetlocal</string>
    <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
    <key>CFBundleName</key><string>ANet Local</string>
    <key>CFBundleDisplayName</key><string>ANet One Core</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>$version</string>
    <key>CFBundleVersion</key><string>$build</string>
    <key>LSApplicationCategoryType</key><string>public.app-category.utilities</string>
    <key>LSMinimumSystemVersion</key><string>14.0</string>
    <key>LSUIElement</key><true/>
    <key>NSHighResolutionCapable</key><true/>
    <key>NSHumanReadableCopyright</key><string>Copyright 2026 Agent Network</string>
    <key>NSLocalNetworkUsageDescription</key><string>ANet One 通过本地网络为已配对的 ANet Card 与手机提供服务，并响应设备的配对请求。</string>
    <key>NSBonjourServices</key><array><string>_anet-gw._tcp</string></array>
    <key>NSSpeechRecognitionUsageDescription</key><string>ANet One 在本机识别设备发送的语音，音频不离开这台 Mac。</string>
</dict>
</plist>
PLIST
plutil -lint "$app/Contents/Info.plist" >/dev/null

# Signing from an SSH session needs a keychain that is unlocked there: a
# dedicated build keychain (--keychain), or scripts/sign_in_session.sh, which
# signs inside the GUI session with the login keychain.
if [ "${ANETLOCAL_SKIP_SIGN:-}" = 1 ]; then
    echo "build_app: built $app ($version, build $build), not signed"
else
    # shellcheck disable=SC2086 # the options are single words
    sh "$root/scripts/sign_app.sh" $sign_args
fi
