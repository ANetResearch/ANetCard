#!/bin/sh
# Build, sign and stage an ANet Card firmware release (docs/ota.rst).
#
#   tools/release_firmware.sh            build both images and stage the release
#   tools/release_firmware.sh --publish  also create the GitHub Release v<version>
#
# Steps:
#   1. builds the product firmware and the hardware health check image with
#      tools/build.sh; both are signed with the ANet Card update key;
#   2. stages build/release/<version>/: both images, the bootloader, partition
#      table, initial OTA data, the asset packs, SHA256SUMS.txt and
#        ota.json    the update manifest the cards read (product image), with
#                    the health check image listed for ANet Local;
#        flash.json  the part list of each image for the web flasher;
#   3. mirrors the release into build/site/firmware/ (GitHub Pages: the cards'
#      web update source and site/flash.html read it there, because release
#      assets are not readable from a browser page);
#   4. with --publish, creates the GitHub Release v<version> with the files as
#      assets (gh; GH_TOKEN_FILE names a file holding a token).
# Publishing the site (tools/publish_site.sh) is a separate, deliberate step.
#
# Environment:
#   ANETCARD_SKIP_BUILD=1  stage the images already in build/firmware and build/health
#   GH_TOKEN_FILE          token file for --publish
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
publish=0
[ "${1:-}" = "--publish" ] && publish=1

version=$(sed -n 's/^set(PROJECT_VER "\(.*\)")/\1/p' "$root/firmware/CMakeLists.txt")
[ -n "$version" ] || { echo "no PROJECT_VER in firmware/CMakeLists.txt" >&2; exit 1; }

if [ "${ANETCARD_SKIP_BUILD:-0}" != 1 ]; then
    ANETCARD_VARIANT=app "$root/tools/build.sh"
    ANETCARD_VARIANT=health "$root/tools/build.sh"
fi

app="$root/build/firmware"
health="$root/build/health"
for f in "$app/anet_card.bin" "$health/anet_card.bin" "$root/build/bootanim.bin" "$root/build/uianim.bin" \
         "$root/build/readfont.bin" "$root/build/pagerfont.bin"; do
    [ -r "$f" ] || { echo "missing $f" >&2; exit 1; }
done
# Both images must share one layout. The two bootloaders differ only in their
# build time stamp; the product build's bootloader is shipped with both.
cmp -s "$app/partition_table/partition-table.bin" "$health/partition_table/partition-table.bin" ||
    { echo "the two images were built with different partition tables" >&2; exit 1; }

out="$root/build/release/$version"
rm -rf "$out"
mkdir -p "$out"
cp "$app/anet_card.bin" "$out/anet-card-app-$version.bin"
cp "$health/anet_card.bin" "$out/anet-card-health-$version.bin"
cp "$app/bootloader/bootloader.bin" "$out/bootloader.bin"
cp "$app/partition_table/partition-table.bin" "$out/partition-table.bin"
cp "$app/ota_data_initial.bin" "$out/ota_data_initial.bin"
cp "$root/build/bootanim.bin" "$root/build/uianim.bin" "$root/build/readfont.bin" "$root/build/pagerfont.bin" "$out/"

python3 - "$out" "$version" "$root/firmware/partitions.csv" <<'EOF'
import hashlib, json, os, sys

out, version, table = sys.argv[1:4]

def info(name):
    data = open(os.path.join(out, name), "rb").read()
    return {"file": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}

# Offsets from the partition table, so the flasher always matches the layout.
offsets = {}
for line in open(table):
    line = line.split("#", 1)[0].strip()
    if not line:
        continue
    cols = [c.strip() for c in line.split(",")]
    offsets[cols[0]] = int(cols[3], 0)
for name in ("otadata", "ota_0", "bootanim", "pagerfont", "uianim", "fonts"):
    assert name in offsets, name

app = info(f"anet-card-app-{version}.bin")
health = info(f"anet-card-health-{version}.bin")
if app["size"] > offsets["ota_1"] - offsets["ota_0"]:
    sys.exit("the product image does not fit its slot")

def parts(image):
    # The NVS and store partitions are never written: settings, contacts,
    # messages and the card's identity stay on the card.
    return [
        dict(info("bootloader.bin"), offset=0x0),
        dict(info("partition-table.bin"), offset=0x8000),
        dict(info("ota_data_initial.bin"), offset=offsets["otadata"]),
        dict(image, offset=offsets["ota_0"]),
        dict(info("bootanim.bin"), offset=offsets["bootanim"]),
        dict(info("pagerfont.bin"), offset=offsets["pagerfont"]),
        dict(info("uianim.bin"), offset=offsets["uianim"]),
        dict(info("readfont.bin"), offset=offsets["fonts"]),
    ]

def rel(entry):
    return dict(entry, file=f"{version}/{entry['file']}", version=version)

json.dump({"app": rel(app), "health": rel(health)}, open(os.path.join(out, "ota.json"), "w"), indent=1)
json.dump({
    "version": version,
    "chip": "ESP32-C6",
    "flash": {"mode": "dio", "freq": "80m", "size": "16MB"},
    "variants": {
        "app": {"title": "应用固件", "parts": parts(app)},
        "health": {"title": "硬件检测固件", "parts": parts(health)},
    },
}, open(os.path.join(out, "flash.json"), "w"), indent=1)

with open(os.path.join(out, "SHA256SUMS.txt"), "w") as sums:
    for name in sorted(os.listdir(out)):
        if name.endswith(".bin"):
            sums.write(f"{info(name)['sha256']}  {name}\n")
EOF

# The Pages mirror: firmware/<version>/ plus the latest manifests at the top.
pages="$root/build/site/firmware"
mkdir -p "$pages"
rm -rf "$pages/$version"
cp -R "$out" "$pages/$version"
rm -f "$pages/$version/ota.json"
python3 - "$out/ota.json" "$pages/ota.json" "$pages/index.json" "$version" <<'EOF'
import json, sys
src, ota, index, version = sys.argv[1:5]
json.dump(json.load(open(src)), open(ota, "w"), indent=1)
json.dump({"latest": version, "flash": f"{version}/flash.json"}, open(index, "w"), indent=1)
EOF
echo "staged $out and mirrored it to build/site/firmware ($version)"

if [ "$publish" = 1 ]; then
    : "${GH_TOKEN_FILE:?set GH_TOKEN_FILE to a file holding a GitHub token with contents write access}"
    GH_TOKEN=$(cat "$GH_TOKEN_FILE") gh release create "v$version" --repo ANetResearch/ANetCard \
        --title "ANet Card $version" \
        --notes "ANet Card 固件 $version：应用固件与硬件检测固件。卡片通过 ANet Local 或网页更新源获取应用固件；首次安装与硬件检测使用网页刷写工具（https://anetresearch.github.io/ANetCard/flash.html）。映像均以 ANet Card 更新密钥签名，SHA-256 见 SHA256SUMS.txt。" \
        "$out"/*.bin "$out/ota.json" "$out/flash.json" "$out/SHA256SUMS.txt"
fi
