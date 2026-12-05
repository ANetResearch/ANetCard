#!/bin/sh
# Build ANet Card Firmware in the pinned ESP-IDF 6.1 container (the same image
# digest that HiYaKa mGBA v0.2.0 was released with).
# Usage: tools/build.sh [idf.py arguments...]   (default: build)
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
image=${ANETCARD_IDF_IMAGE:-espressif/idf@sha256:81893c71bb5e570088901f21def8684c25cd2a9020281bd01b843a7655edb18c}
mkdir -p "$root/build"
[ "$#" -gt 0 ] || set -- build
exec docker run --rm \
    --user "$(id -u):$(id -g)" \
    -e HOME=/tmp \
    -e IDF_GIT_SAFE_DIR=/opt/esp/idf:/project \
    -v "$root:/project" \
    -w /project/firmware \
    "$image" \
    idf.py -B /project/build/firmware "$@"
