# Kết quả đo tải (A18)

Công cụ: `tools/loadtest.c` — N client đồng thời, mỗi client
CONNECT 1 lần rồi gửi `n` lệnh `SET <id> ... power on|off` luân phiên.
Đo độ trễ từng lệnh (CLOCK_MONOTONIC), in ops/sec + p50/p95/p99 + % lỗi.

## Cách chạy

```bash
make                                    # build device_sim + loadtest
./build/device_sim device/devices.conf & # server bản console
ulimit -n 4096                          # nếu client nhiều
./build/loadtest -c 100 -n 100          # 100 client x 100 lệnh
./build/loadtest -h <ip_pi> -c 100 -n 100   # đo trên Raspberry Pi
```

Tuỳ chọn: `-h host -p port -d DEVICE -a app_id -k password -c clients
-n commands -t timeout_ms`.

## Kịch bản & ghi lại

| Kịch bản | Tham số | Ghi lại |
|---|---|---|
| Nhiều client | 10 → 100 → 500 → 1000 client × 100 lệnh | ops/sec, p50/p95/p99, % lỗi |
| Bão xác thực | CONNECT sai mật khẩu liên tục | không sập, 429 sau 5 lần sai |
| Kết nối lâu | 200 client giữ 10 phút | RAM, số luồng, rò bộ nhớ |
| Quét dồn dập | 100 SCAN/giây | tỉ lệ có phản hồi |
| Laptop vs Pi | 100 client | so sánh hiệu năng 2 máy |

## Kết quả mẫu (điền sau khi chạy)

```
# ./build/loadtest -c 100 -n 100   (device_sim bản console, WSL)
clients:      100
commands:     100 (SET power on/off)
total_ops:    10000
wall_time:    ...
ops/sec:      ...
errors:       ...
latency ms:   p50=... p95=... p99=...
```

So sánh trước/sau thread pool (A19): thread pool 16 worker giới hạn
số luồng, tránh tạo huỷ pthread liên tục; hàng đợi unbounded nên client
dư vẫn được phục vụ lần lượt.
