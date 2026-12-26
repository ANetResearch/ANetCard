#!/bin/sh
# Builds the core check in the pinned ESP-IDF 6.1 container of tools/build.sh. No signing key is needed.
#   build.sh [idf.py arguments...]      default: build, into build/ beside this file
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
image=${ANETCARD_IDF_IMAGE:-espressif/idf@sha256:81893c71bb5e570088901f21def8684c25cd2a9020281bd01b843a7655edb18c}
[ "$#" -gt 0 ] || set -- build
exec docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -e IDF_GIT_SAFE_DIR=/opt/esp/idf:/project -v "$here:/project" -w /project "$image" idf.py "$@"
