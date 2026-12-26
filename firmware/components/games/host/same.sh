#!/bin/sh
# Compares a game of the card with that of the page.   same.sh <small|run|quiet|palace> [seeds...]
# PAGE: the folder src/js/os of the landing page (ANetCardPCB, launch/site).
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd); id=$1; shift; [ "$#" -gt 0 ] || set -- 1 2 3 4 5 6 7 12 99 12345
PAGE=${PAGE:-/data/projs/anet-card-pcb/launch/site/src/js/os}; t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
g++ -std=gnu++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -DWITH_$id -I"$here/../include" -I"$here/../src" -o "$t/play" "$here/play.cc" "$here/../src/pen.cc" "$here/../src/parts.cc" "$here/../src/$id"/*.cc "$here/../src/cards.cc"
bad=0
one() {
    node "$here/play.mjs" "$PAGE" "$@" > "$t/a" 2> "$t/ae" || { tail -3 "$t/ae"; bad=1; }
    "$t/play" "$@" > "$t/b" 2> "$t/be" || { head -8 "$t/be"; bad=1; }
    if cmp -s "$t/a" "$t/b"; then echo "same     $* ($(wc -l < "$t/a") lines)"; else bad=1; echo "DIFFERS  $*"; diff "$t/a" "$t/b" | head -5; fi
}
one "$id" 0 cover 300
for s in "$@"; do one "$id" "$s" auto 9000; one "$id" "$s" hands 3600 400; done
exit $bad
