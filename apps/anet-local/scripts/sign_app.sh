#!/bin/sh
# Signs and verifies "build/ANet Local.app".
#
#   scripts/sign_app.sh [--install] [--zip]
#
# The identity, keychain and keychain password file come from the environment
# (ANETLOCAL_IDENTITY, ANETLOCAL_KEYCHAIN, ANETLOCAL_KEYCHAIN_PASSWORD_FILE; see
# build_app.sh). With a Developer ID identity the app is signed for
# distribution: hardened runtime, secure timestamp, the entitlements in
# Resources/ANetLocal.entitlements, the nested tool first and the app last
# (no --deep), then checked for what notarisation requires. Other identities
# (Apple Development, ad hoc) sign without a timestamp, for this Mac.
#
#   --install  copies the app to /Applications (the running app must have quit)
#   --zip      writes build/ANet-Local-<version>.zip with ditto (keeps the signature)
#
# Run it in a terminal of the GUI session, through sign_in_session.sh, or over
# SSH with a build keychain. The keychain password is never printed.
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
app="$root/build/ANet Local.app"
entitlements="$root/Resources/ANetLocal.entitlements"
keychain=${ANETLOCAL_KEYCHAIN:-}
install=0
zip=0
for arg in "$@"; do
    case "$arg" in
        --install) install=1 ;;
        --zip) zip=1 ;;
        "") ;;
        *) echo "sign_app: unknown argument $arg"; echo "sign_app: failed"; exit 2 ;;
    esac
done

fail() {
    echo "sign_app: $*"
    echo "sign_app: failed"
    exit 1
}

[ -d "$app" ] || fail "$app is missing; run scripts/build_app.sh first"
[ -f "$entitlements" ] || fail "$entitlements is missing"

if [ -n "$keychain" ]; then
    [ -f "$keychain" ] || fail "keychain not found: $keychain"
    if [ -n "${ANETLOCAL_KEYCHAIN_PASSWORD_FILE:-}" ]; then
        pwfile=$ANETLOCAL_KEYCHAIN_PASSWORD_FILE
        [ -f "$pwfile" ] || fail "keychain password file not found: $pwfile"
        [ "$(stat -f '%u' "$pwfile")" = "$(id -u)" ] || fail "the keychain password file must belong to this user"
        case "$(stat -f '%Lp' "$pwfile")" in
            600 | 400) ;;
            *) fail "the keychain password file must have mode 600" ;;
        esac
        pw=""
        IFS= read -r pw <"$pwfile" || true
        [ -n "$pw" ] || fail "the first line of the keychain password file is empty"
        if ! security unlock-keychain -p "$pw" "$keychain" >/dev/null 2>&1; then
            pw=""
            fail "cannot unlock $keychain"
        fi
        pw=""
        echo "sign_app: unlocked the build keychain"
    fi
fi

# The identity: explicit, else the keychain's single Developer ID Application
# identity, else the first Apple Development identity, else ad hoc.
identity=${ANETLOCAL_IDENTITY:-}
if [ -z "$identity" ] && [ -n "$keychain" ]; then
    count=$(security find-identity -v -p codesigning "$keychain" 2>/dev/null | grep -c '"Developer ID Application: ' || true)
    [ "$count" = 1 ] || fail "$count Developer ID Application identities in $keychain; set ANETLOCAL_IDENTITY"
    identity=$(security find-identity -v -p codesigning "$keychain" | awk '/"Developer ID Application: /{print $2; exit}')
fi
if [ -z "$identity" ]; then
    identity=$(security find-identity -v -p codesigning | sed -n 's/.*"\(Apple Development: [^"]*\)".*/\1/p' | head -1)
fi
[ -n "$identity" ] || identity=-

# Which kind of identity it is (a SHA-1 hash is looked up by its name).
kind=adhoc
if [ "$identity" != "-" ]; then
    if [ -n "$keychain" ]; then
        listed=$(security find-identity -v -p codesigning "$keychain" 2>/dev/null)
    else
        listed=$(security find-identity -v -p codesigning 2>/dev/null)
    fi
    name=$(printf '%s\n' "$listed" | awk -v id="$identity" 'index($0, id) { sub(/^[^"]*"/, ""); sub(/".*$/, ""); print; exit }')
    case "${name:-$identity}" in
        "Developer ID Application: "*) kind=distribution ;;
        *) kind=development ;;
    esac
fi

set -- --force --options runtime --entitlements "$entitlements" --sign "$identity"
if [ "$kind" = distribution ]; then
    set -- "$@" --timestamp
else
    set -- "$@" --timestamp=none
fi
[ -n "$keychain" ] && set -- "$@" --keychain "$keychain"

# Nested code first, then the app (no --deep: each piece is signed once, with its own options).
codesign "$@" --identifier cn.org.agentnetwork.anetlocal.tool "$app/Contents/Resources/bin/anet-local-tool" ||
    fail "cannot sign anet-local-tool"
codesign "$@" "$app" || fail "cannot sign the app"
codesign --verify --strict --deep --verbose=1 "$app" 2>&1 | sed 's/^/sign_app: /'
codesign --verify --strict --deep "$app" 2>/dev/null || fail "the signature does not verify"

case "$kind" in
    distribution)
        for code in "$app" "$app/Contents/Resources/bin/anet-local-tool"; do
            info=$(codesign -dvv "$code" 2>&1)
            printf '%s\n' "$info" | grep -q '^Authority=Developer ID Application: ' || fail "$code is not signed with Developer ID"
            printf '%s\n' "$info" | grep -q '^Timestamp=' || fail "$code has no secure timestamp"
            printf '%s\n' "$info" | grep -q 'flags=.*runtime' || fail "$code has no hardened runtime"
            if codesign -d --entitlements - "$code" 2>/dev/null | grep -q 'get-task-allow'; then
                fail "$code carries get-task-allow"
            fi
        done
        # Before notarisation Gatekeeper answers "Unnotarized Developer ID"; after it, "Notarized Developer ID".
        spctl --assess --type execute -vv "$app" 2>&1 | grep -v '^origin=' | sed 's/^/sign_app: spctl: /' || true
        echo "sign_app: signed for distribution (Developer ID Application, hardened runtime, secure timestamp)" ;;
    development) echo "sign_app: signed for development (Apple Development, hardened runtime)" ;;
    *) echo "sign_app: signed ad hoc (hardened runtime); this build runs on this Mac only" ;;
esac

if [ "$zip" = 1 ]; then
    version=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$app/Contents/Info.plist")
    out="$root/build/ANet-Local-$version.zip"
    rm -f "$out"
    ditto -c -k --keepParent "$app" "$out" || fail "cannot write $out"
    echo "sign_app: wrote $out"
fi
if [ "$install" = 1 ]; then
    ditto "$app" "/Applications/ANet Local.app.new" && rm -rf "/Applications/ANet Local.app" &&
        mv "/Applications/ANet Local.app.new" "/Applications/ANet Local.app" && echo "sign_app: installed /Applications/ANet Local.app"
fi
echo "sign_app: done"
