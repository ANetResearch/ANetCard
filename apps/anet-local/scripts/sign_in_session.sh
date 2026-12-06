#!/bin/sh
# Signs "build/ANet Local.app" from an SSH session: codesign needs the login
# keychain of the GUI session, so the signing runs there as a one-shot
# launch agent that is removed afterwards.
#   scripts/sign_in_session.sh [--install]
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
label=cn.org.agentnetwork.anetlocal.sign
plist="$HOME/Library/LaunchAgents/$label.plist"
log="$root/build/sign.log"
rm -f "$log"
cat > "$plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>Label</key><string>$label</string>
  <key>ProgramArguments</key><array>
    <string>/bin/sh</string><string>$root/scripts/sign_app.sh</string><string>${1:-}</string>
  </array>
  <key>StandardOutPath</key><string>$log</string>
  <key>StandardErrorPath</key><string>$log</string>
  <key>RunAtLoad</key><true/>
</dict></plist>
PLIST
uid=$(id -u)
launchctl bootout "gui/$uid/$label" 2>/dev/null || true
launchctl bootstrap "gui/$uid" "$plist"
for _ in $(seq 1 120); do
    grep -q '^sign_app: \(done\|failed\)' "$log" 2>/dev/null && break
    sleep 1
done
launchctl bootout "gui/$uid/$label" 2>/dev/null || true
rm -f "$plist"
cat "$log"
grep -q '^sign_app: done' "$log"
