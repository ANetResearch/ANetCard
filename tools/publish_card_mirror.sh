#!/bin/sh
# Publish the web flasher and the firmware mirror to https://agentnetwork.org.cn/card/
# (docs/ota.rst). The same files as the GitHub Pages copy (build/site): the
# flasher page becomes index.html, and every file it fetches comes from this
# server, which is reachable from mainland China without the delays of
# GitHub Pages.
#
#   tools/publish_card_mirror.sh
#
# Environment:
#   ANETCARD_MIRROR_HOST  ssh destination of the mirror server (required)
#   ANETCARD_MIRROR_DIR   directory nginx serves as /card/ (default /var/www/anet-card)
#   ANETCARD_MIRROR_JUMP  optional ssh jump host, when the direct route is unreliable
#
# Files are uploaded with --delay-updates: new images and manifests appear
# together at the end, so a card never reads an ota.json whose image is not
# there yet. Run tools/release_firmware.sh and tools/build_site.py first.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${ANETCARD_MIRROR_HOST:?set ANETCARD_MIRROR_HOST to the ssh destination of the mirror server}"
host=$ANETCARD_MIRROR_HOST
dir=${ANETCARD_MIRROR_DIR:-/var/www/anet-card}
site="$root/build/site"
out="$root/build/card"
for f in flash.html smiley.svg brand/anet-card-wordmark-dark.svg firmware/ota.json firmware/index.json; do
    [ -f "$site/$f" ] || { echo "missing $site/$f (run tools/release_firmware.sh and tools/build_site.py)" >&2; exit 1; }
done

rm -rf "$out"
mkdir -p "$out/brand"
sed -e 's|https://anetresearch.github.io/ANetCard/flash.html|https://agentnetwork.org.cn/card/|g' \
    -e 's|https://anetresearch.github.io/ANetCard/flash/|https://agentnetwork.org.cn/card/flash/|g' \
    "$site/flash.html" > "$out/index.html"
cp "$site/smiley.svg" "$out/"
cp "$site/brand/anet-card-wordmark-dark.svg" "$out/brand/"
cp -R "$site/flash" "$site/vendor" "$site/firmware" "$out/"
(cd "$out" && find . -type f | LC_ALL=C sort | xargs sha256sum) > "$root/build/card.sha256"

ssh_cmd="ssh -o BatchMode=yes -o ConnectTimeout=30 -o ServerAliveInterval=15"
[ -n "${ANETCARD_MIRROR_JUMP:-}" ] && ssh_cmd="$ssh_cmd -J $ANETCARD_MIRROR_JUMP"
$ssh_cmd "$host" "mkdir -p '$dir'"
rsync -rlt --delete --delay-updates --chmod=D755,F644 -e "$ssh_cmd" "$out/" "$host:$dir/"
# Verify what the server now holds against what was built.
$ssh_cmd "$host" "cd '$dir' && find . -type f | LC_ALL=C sort | xargs sha256sum" > "$root/build/card.remote.sha256"
if cmp -s "$root/build/card.sha256" "$root/build/card.remote.sha256"; then
    echo "published $(wc -l < "$root/build/card.sha256") files to $host:$dir"
else
    echo "the server copy differs from build/card" >&2
    exit 1
fi
