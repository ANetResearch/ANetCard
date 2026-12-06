#!/usr/bin/env bash
# Installs the ANet Card bridge on a Mac that runs the ANet node, as two
# LaunchAgents of the logged-in user:
#   cn.org.agentnetwork.anetcard.node    runs "anet up" at login (the daemon then runs in the background)
#   cn.org.agentnetwork.anetcard.bridge  runs anet_bridge.py serve, restarted if it exits
# Expects anet at ~/.local/bin/anet (or on PATH) and anet_bridge.py next to this script or at ~/anet-node.
#
#   tools/anet_bridge/install_mac.sh            install or update, then (re)start
#   tools/anet_bridge/install_mac.sh uninstall  stop and remove both agents (the node's data stays)
set -euo pipefail

AGENTS="$HOME/Library/LaunchAgents"
NODE_LABEL=cn.org.agentnetwork.anetcard.node
BRIDGE_LABEL=cn.org.agentnetwork.anetcard.bridge
DOMAIN="gui/$(id -u)"
HERE="$(cd "$(dirname "$0")" && pwd)"
DEST="$HOME/anet-node"
ANET="$(command -v anet || echo "$HOME/.local/bin/anet")"
LISTEN="${ANETCARD_BRIDGE_LISTEN:-0.0.0.0:47300}"

stop() { launchctl bootout "$DOMAIN/$1" 2>/dev/null || true; }

if [ "${1:-}" = uninstall ]; then
  stop "$BRIDGE_LABEL"; stop "$NODE_LABEL"
  rm -f "$AGENTS/$BRIDGE_LABEL.plist" "$AGENTS/$NODE_LABEL.plist"
  echo "removed both agents; the node data in ~/.anet and the card secrets in ~/.config/anetcard are kept"
  exit 0
fi

[ -x "$ANET" ] || { echo "anet not found (expected at $ANET)"; exit 1; }
mkdir -p "$AGENTS" "$DEST" "$HOME/Library/Logs"
[ "$HERE/anet_bridge.py" -ef "$DEST/anet_bridge.py" ] || install -m 755 "$HERE/anet_bridge.py" "$DEST/anet_bridge.py"

cat > "$AGENTS/$NODE_LABEL.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>Label</key><string>$NODE_LABEL</string>
  <key>ProgramArguments</key><array><string>$ANET</string><string>up</string></array>
  <key>RunAtLoad</key><true/>
  <key>StandardOutPath</key><string>$HOME/Library/Logs/anetcard-node.log</string>
  <key>StandardErrorPath</key><string>$HOME/Library/Logs/anetcard-node.log</string>
</dict></plist>
EOF

cat > "$AGENTS/$BRIDGE_LABEL.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>Label</key><string>$BRIDGE_LABEL</string>
  <key>ProgramArguments</key><array>
    <string>/usr/bin/python3</string><string>$DEST/anet_bridge.py</string><string>serve</string>
    <string>--listen</string><string>$LISTEN</string>
  </array>
  <key>EnvironmentVariables</key><dict><key>PATH</key><string>$(dirname "$ANET"):/usr/bin:/bin</string></dict>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>ThrottleInterval</key><integer>10</integer>
  <key>StandardOutPath</key><string>$HOME/Library/Logs/anetcard-bridge.log</string>
  <key>StandardErrorPath</key><string>$HOME/Library/Logs/anetcard-bridge.log</string>
</dict></plist>
EOF

stop "$BRIDGE_LABEL"; stop "$NODE_LABEL"
launchctl bootstrap "$DOMAIN" "$AGENTS/$NODE_LABEL.plist"
launchctl bootstrap "$DOMAIN" "$AGENTS/$BRIDGE_LABEL.plist"
echo "installed; bridge on $LISTEN, log ~/Library/Logs/anetcard-bridge.log"
