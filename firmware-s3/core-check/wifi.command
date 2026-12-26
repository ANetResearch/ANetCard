#!/bin/bash
# Run on the machine the board is connected to: gives the board a network over the serial port and starts the whole check again.
# The password is typed here, goes to the board only, and is neither shown nor kept in a file.
cd "$(dirname "$0")" || exit 1
PORT=${ANETCARD_PORT:-$(ls /dev/cu.wchusbserial* 2>/dev/null | head -1)}; [ -n "$PORT" ] || { echo "没有找到开发板"; exit 1; }
read -r -p "Wi-Fi 名称（仅支持 2.4 GHz）: " NAME; read -r -s -p "Wi-Fi 密码（输入时不显示）: " PASS; echo; echo "正在写入并重新检测，约 2 分钟 ..."
printf '%s\n%s\n' "$NAME" "$PASS" | ~/yaka-tools/bin/python send.py "$PORT"
