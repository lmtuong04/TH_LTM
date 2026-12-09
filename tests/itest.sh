#!/usr/bin/env bash
# Test tích hợp (B15): chạy device_sim bản console -> quét UDP ->
# kết nối TCP -> điều khiển -> thống kê. Cần: bash, nc (cho UDP),
# build/device_sim đã build (make all).
set -u
cd "$(dirname "$0")/.."

SIM=./build/device_sim
CONF=device/devices.conf
UDP_PORT=50000
TCP_PORT=50001
PASS=0
FAIL=0

ok()   { PASS=$((PASS+1)); echo "  PASS: $1"; }
bad()  { FAIL=$((FAIL+1)); echo "  FAIL: $1"; }
check(){ if eval "$2"; then ok "$1"; else bad "$1"; fi; }

command -v nc >/dev/null || { echo "itest: thieu nc (sudo apt install netcat-openbsd)"; exit 1; }
[ -x "$SIM" ] || { echo "itest: chua co $SIM - chay 'make' truoc"; exit 1; }

"$SIM" "$CONF" >/tmp/device_sim_itest.log 2>&1 &
SIM_PID=$!
trap 'kill $SIM_PID 2>/dev/null' EXIT
sleep 0.5
kill -0 $SIM_PID 2>/dev/null || { echo "itest: device_sim khong chay duoc"; cat /tmp/device_sim_itest.log; exit 1; }

echo "== Quet UDP =="
SCAN_OUT=$(echo "SCAN itest-app" | nc -u -w1 127.0.0.1 $UDP_PORT | sort)
echo "$SCAN_OUT" | sed 's/^/  /'
check "thay DEVICE LIGHT-01" "grep -q '^DEVICE LIGHT-01 light 50001' <<<\"\$SCAN_OUT\""
check "thay DEVICE FAN-01"    "grep -q '^DEVICE FAN-01 fan 50001' <<<\"\$SCAN_OUT\""
check "thay DEVICE AC-01"     "grep -q '^DEVICE AC-01 ac 50001' <<<\"\$SCAN_OUT\""
check "5 thiet bi"            "[ \$(grep -c '^DEVICE ' <<<\"\$SCAN_OUT\") -eq 5 ]"

echo "== TCP: CONNECT / SET / INFO / STATS =="
exec 3<>/dev/tcp/127.0.0.1/$TCP_PORT || { bad "mo ket noi TCP"; exit 1; }

printf 'CONNECT LIGHT-01 itest-app 1234\n' >&3
IFS= read -r -t 3 R1 <&3
check "CONNECT -> 200 <token>" "[[ \$R1 == 200\ * ]]"
TOKEN=${R1#200 }

printf 'SET LIGHT-01 itest-app %s power on\n' "$TOKEN" >&3
IFS= read -r -t 3 R2 <&3
check "SET power on -> 200 power=40" "[[ \$R2 == '200 power=40' ]]"

printf 'SET LIGHT-01 itest-app %s power off\n' "$TOKEN" >&3
IFS= read -r -t 3 R3 <&3
check "SET power off -> 200 power=0" "[[ \$R3 == '200 power=0' ]]"

printf 'INFO LIGHT-01 itest-app %s\n' "$TOKEN" >&3
IFS= read -r -t 3 R4 <&3
check "INFO -> type=light on=0" "[[ \$R4 == '200 type=light on=0 power=0' ]]"

printf 'SET LIGHT-01 itest-app %s power on\n' "$TOKEN" >&3
IFS= read -r -t 3 R5 <&3
TODAY=$(date +%F)
printf 'STATS LIGHT-01 itest-app %s DAY %s\n' "$TOKEN" "$TODAY" >&3
IFS= read -r -t 3 R6 <&3
check "STATS -> 200 hours=" "[[ \$R6 == 200\ hours=*kwh=* ]]"

printf 'CONNECT LIGHT-01 itest-app sai-mk\n' >&3
IFS= read -r -t 3 R7 <&3
check "sai mat khau -> 401" "[[ \$R7 == 401* ]]"

printf 'QUIT\n' >&3
exec 3<&-
exec 3>&-

echo "== Ket qua: $PASS PASS, $FAIL FAIL =="
[ $FAIL -eq 0 ]
