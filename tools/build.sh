#!/bin/sh
# Build ANet Card Firmware in the pinned ESP-IDF 6.1 container (the same image
# digest that HiYaKa mGBA v0.2.0 was released with).
# Usage: tools/build.sh [idf.py arguments...]   (default: build)
#   ANETCARD_VARIANT      app (default): the product firmware, build/firmware
#                         health: the hardware health check, build/health
#   ANETCARD_SIGNING_DIR  directory holding ota-signing-key.pem, the ECDSA
#                         P-256 key every image is signed with (default
#                         ~/.config/anetcard/signing; never in the repository)
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
image=${ANETCARD_IDF_IMAGE:-espressif/idf@sha256:81893c71bb5e570088901f21def8684c25cd2a9020281bd01b843a7655edb18c}
signing=${ANETCARD_SIGNING_DIR:-$HOME/.config/anetcard/signing}
variant=${ANETCARD_VARIANT:-app}
if [ ! -r "$signing/ota-signing-key.pem" ]; then
    echo "missing $signing/ota-signing-key.pem: images are signed with the ANet Card update key" >&2
    echo "(set ANETCARD_SIGNING_DIR, or generate one: espsecure generate-signing-key --version 2 --scheme ecdsa256)" >&2
    exit 1
fi
[ "$#" -gt 0 ] || set -- build
case "$variant" in
    app) set -- -B /project/build/firmware "$@" ;;
    health) set -- -B /project/build/health -D SDKCONFIG=/project/build/health/sdkconfig \
                -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.health" "$@" ;;
    *) echo "unknown ANETCARD_VARIANT=$variant (app or health)" >&2; exit 1 ;;
esac
mkdir -p "$root/build"
exec docker run --rm \
    --user "$(id -u):$(id -g)" \
    -e HOME=/tmp \
    -e IDF_GIT_SAFE_DIR=/opt/esp/idf:/project \
    -v "$root:/project" \
    -v "$signing:/signing:ro" \
    -w /project/firmware \
    "$image" \
    idf.py "$@"
