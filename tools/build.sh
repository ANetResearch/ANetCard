#!/bin/sh
# Build ANet Card Firmware in the pinned ESP-IDF 6.1 container (the same image
# digest that HiYaKa mGBA v0.2.0 was released with).
# Usage: tools/build.sh [idf.py arguments...]   (default: build)
#   ANETCARD_VARIANT      app (default): the product firmware, build/firmware
#                         health: the hardware health check, build/health
#   ANETCARD_BOARD        c6 (default): HiYaKa ESP32-C6; r30: YaKa v4.0; szpi: the ESP32-S3
#                         development board. The S3 images go to build/<board> and build/<board>-health.
#   ANETCARD_SIGNING_DIR  directory holding ota-signing-key.pem, the ECDSA
#                         P-256 key every image is signed with (default
#                         ~/.config/anetcard/signing; never in the repository)
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
image=${ANETCARD_IDF_IMAGE:-espressif/idf@sha256:81893c71bb5e570088901f21def8684c25cd2a9020281bd01b843a7655edb18c}
signing=${ANETCARD_SIGNING_DIR:-$HOME/.config/anetcard/signing}
variant=${ANETCARD_VARIANT:-app}
board=${ANETCARD_BOARD:-c6}
key=ota-signing-key.pem; how="--version 2 --scheme ecdsa256"
[ "$board" = c6 ] || { key=ota-signing-key-rsa.pem; how="--version 2 --scheme rsa3072"; }   # the ESP32-S3 checks RSA only
if [ ! -r "$signing/$key" ]; then
    echo "missing $signing/$key: images are signed with the ANet Card update key of the board" >&2
    echo "(set ANETCARD_SIGNING_DIR, or generate one: espsecure generate-signing-key $how)" >&2
    exit 1
fi
[ "$#" -gt 0 ] || set -- build
case "$board:$variant" in
    c6:app) set -- -B /project/build/firmware "$@" ;;
    c6:health) set -- -B /project/build/health -D SDKCONFIG=/project/build/health/sdkconfig \
                -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.health" "$@" ;;
    r30:app|szpi:app) set -- -B "/project/build/$board" -D IDF_TARGET=esp32s3 -D "SDKCONFIG=/project/build/$board/sdkconfig" \
                -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.s3;sdkconfig.$board" "$@" ;;
    r30:health|szpi:health) set -- -B "/project/build/$board-health" -D IDF_TARGET=esp32s3 -D "SDKCONFIG=/project/build/$board-health/sdkconfig" \
                -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.s3;sdkconfig.$board;sdkconfig.health" "$@" ;;
    *) echo "unknown ANETCARD_BOARD=$board (c6, r30, szpi) or ANETCARD_VARIANT=$variant (app, health)" >&2; exit 1 ;;
esac
mkdir -p "$root/build"
# A git worktree keeps its history elsewhere; the version step of ESP-IDF reads it.
common=$(git -C "$root" rev-parse --path-format=absolute --git-common-dir 2>/dev/null || echo "$root/.git")
exec docker run --rm \
    -v "$common:$common:ro" \
    --user "$(id -u):$(id -g)" \
    -e HOME=/tmp \
    -e "ANETCARD_TEST_BUILD=${ANETCARD_TEST_BUILD:-}" \
    -e IDF_GIT_SAFE_DIR=/opt/esp/idf:/project \
    -v "$root:/project" \
    -v "$signing:/signing:ro" \
    -w /project/firmware \
    "$image" \
    idf.py "$@"
