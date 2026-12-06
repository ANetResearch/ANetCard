#!/bin/sh
# Builds "ANet Local.app" on a Mac: release binaries, the web UI, icons,
# Info.plist and a code signature.
#   scripts/build_app.sh [--install]
#   ANETLOCAL_IDENTITY  signing identity (default: the first "Apple Development"
#                       identity in the keychain; "-" signs ad hoc)
#   --install           also copies the app to /Applications
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"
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
    <key>CFBundleDisplayName</key><string>ANet Local</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>$version</string>
    <key>CFBundleVersion</key><string>$build</string>
    <key>LSApplicationCategoryType</key><string>public.app-category.utilities</string>
    <key>LSMinimumSystemVersion</key><string>14.0</string>
    <key>LSUIElement</key><true/>
    <key>NSHighResolutionCapable</key><true/>
    <key>NSHumanReadableCopyright</key><string>Copyright 2026 Agent Network</string>
    <key>NSLocalNetworkUsageDescription</key><string>ANet Local 通过本地网络为已配对的 ANet Card 提供服务，并响应卡片的配对请求。</string>
    <key>NSBonjourServices</key><array><string>_anet-gw._tcp</string></array>
    <key>NSSpeechRecognitionUsageDescription</key><string>ANet Local 在本机识别卡片发送的语音，音频不离开这台 Mac。</string>
</dict>
</plist>
PLIST
plutil -lint "$app/Contents/Info.plist" >/dev/null

# Signing needs the login keychain: in an SSH session use
# scripts/sign_in_session.sh, which signs inside the GUI session.
if [ "${ANETLOCAL_SKIP_SIGN:-}" = 1 ]; then
    echo "build_app: built $app ($version, build $build), not signed"
else
    sh "$root/scripts/sign_app.sh" "${1:-}"
fi
