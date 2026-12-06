#!/bin/sh
# Signs and verifies "build/ANet Local.app"; with --install also copies it to
# /Applications. Run in the GUI session (see sign_in_session.sh) or a terminal.
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
app="$root/build/ANet Local.app"
identity=${ANETLOCAL_IDENTITY:-$(security find-identity -v -p codesigning | sed -n 's/.*"\(Apple Development: [^"]*\)".*/\1/p' | head -1)}
[ -n "$identity" ] || identity=-
if codesign --force --options runtime --timestamp=none --sign "$identity" "$app/Contents/Resources/bin/anet-local-tool" &&
   codesign --force --options runtime --timestamp=none --sign "$identity" "$app" &&
   codesign --verify --strict --deep "$app"; then
    echo "sign_app: signed by $identity"
else
    echo "sign_app: failed"
    exit 1
fi
if [ "${1:-}" = "--install" ]; then
    ditto "$app" "/Applications/ANet Local.app.new" && rm -rf "/Applications/ANet Local.app" &&
        mv "/Applications/ANet Local.app.new" "/Applications/ANet Local.app" && echo "sign_app: installed /Applications/ANet Local.app"
fi
echo "sign_app: done"
