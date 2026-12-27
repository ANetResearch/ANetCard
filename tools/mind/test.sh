#!/bin/bash
# The memory store under the address and undefined-behaviour checkers.
set -euo pipefail
cd "$(dirname "$0")/../.."; d=$(mktemp -d); mono=$(find firmware/components/anetlite/third_party/monocypher -name monocypher.c | head -1); f="-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$(dirname "$mono")"
gcc $f -c "$mono" -o "$d/mono.o"; g++ -std=c++20 -Wall -Wextra $f tools/mind/test.cc firmware/main/mind_core.cc firmware/main/mind_tf.cc "$d/mono.o" -o "$d/test"; "$d/test" "$d"
g++ -std=c++20 -Wall -Wextra $f tools/mind/test_tf.cc firmware/main/mind_core.cc firmware/main/mind_tf.cc "$d/mono.o" -o "$d/test_tf"; "$d/test_tf" "$d" ${1:-}
