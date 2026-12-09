#!/usr/bin/env bash
# Build + flash smart_lamp, hoi cau hinh WiFi truoc khi bien dich.
# Chay:  ./flash_wifi.sh            (flash + monitor)
#        ./flash_wifi.sh --no-monitor
set -e
cd "$(dirname "$0")"

PORT="${1:-/dev/ttyUSB0}"
HDR="main/wifi_config.h"

read -rp "SSID WiFi nha [Nha 3BK]: " ssid
ssid="${ssid:-Nha 3BK}"
read -rsp "Mat khau WiFi: " pass; echo
read -rp "Kenh AP trung router [1]: " chan
chan="${chan:-1}"

cat > "$HDR" <<EOF
/* WiFi STA - duoc sinh tu dong boi flash_wifi.sh, dung sua tay. */
#pragma once

#define WIFI_STA_SSID "$ssid"
#define WIFI_STA_PASS "$pass"

/* Kenh 2.4GHz AP phai trung kenh router nha (ESP32 APSTA khoa kenh). */
#define WIFI_AP_CHANNEL $chan
EOF

echo ">> Da ghi $HDR (ssid='$ssid', chan=$chan)"
touch main/main.c   # dam bao ninja thay file doi tren /mnt/d

if [ "$2" = "--no-monitor" ]; then
    idf.py -p "$PORT" flash
else
    idf.py -p "$PORT" flash monitor
fi
