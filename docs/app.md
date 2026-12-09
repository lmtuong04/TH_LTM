# Hướng dẫn chạy smarthome_app (phía client)

## Build

```bash
make            # bản console (laptop/WSL/CI)
make test       # unit test
make coverage   # coverage, ngưỡng 90%
make loadtest   # công cụ đo tải (phía device)
```

## Chạy demo 2 máy (hoặc 2 terminal WSL)

```bash
# Terminal 1: device giả lập (5 thiết bị trong device/devices.conf)
./build/device_sim device/devices.conf

# Terminal 2: ứng dụng người dùng
./build/smarthome_app
```

Mật khẩu mặc định của mọi thiết bị trong `devices.conf`: `1234`.

> WSL2 dùng NAT nên UDP broadcast không ra LAN thật — demo trên cùng
> máy WSL hoạt động bình thường; điều khiển Pi thật cần
> `networkingMode=mirrored` trong `.wslconfig` hoặc chạy app trên
> Linux/Windows native.

## Menu chính

| # | Chức năng | Ghi chú |
|---|-----------|---------|
| 1–7 | Quản lý nhà/phòng | thêm/sửa/xoá, xem danh sách |
| 8 | Quét & thêm thiết bị | UDP broadcast SCAN, chọn từ danh sách |
| 9 | Kết nối thiết bị | CONNECT -> nhận token, bắt buộc trước khi điều khiển |
| 10 | Đổi mật khẩu | PASSWD; token bị thu hồi -> phải kết nối lại |
| 11 | Điều khiển đèn/quạt | power on/off, tốc độ quạt 1–3 |
| 12 | Xem chi tiết | INFO: loại, trạng thái, công suất |
| 13 | Thống kê điện năng | STATS ngày/tháng/năm: giờ chạy, kWh, tiền ước tính |
| 14 | Tổng quan thiết bị | B16: bảng ANSI màu — xanh BAT, đỏ TAT, vàng offline |
| 15 | Hẹn giờ | B16: TIMER ON/OFF <giây> hoặc CANCEL |

## Màn hình tổng quan (menu 14)

In bảng mọi thiết bị trong model với mã màu ANSI:

- **xanh lá** — đang bật (kèm công suất W)
- **đỏ** — đang tắt
- **vàng** — offline / lỗi mạng
- **mờ** — chưa kết nối (chưa có token, vào menu 9 trước)

Thiết bị không phản hồi trong 1.5s được đánh "offline".

## Hẹn giờ (menu 15)

Chọn thiết bị đã kết nối -> chọn:

1. Bật sau N giây
2. Tắt sau N giây
3. Huỷ hẹn giờ (CANCEL)

Gửi lệnh `TIMER <id> <app_id> <token> ON|OFF <s>` hoặc `... CANCEL`
tới `TCP :50001`. Scheduler phía device tự áp dụng đúng giờ.

## Token & bảo mật

- Mỗi lần CONNECT server cấp token ngẫu nhiên 32 ký tự gắn `app_id`
  (app tự sinh ID 32 hex, lưu trong file storage).
- Token hết hạn sau **1 giờ**; mọi lệnh cần `<app_id> <token>`.
- Sai mật khẩu **5 lần** -> thiết bị khoá **5 phút** (429 LOCKED).
- PASSWD thành công -> mọi token của app bị thu hồi.

## Lưu trữ

App lưu nhà/phòng/thiết bị/token vào file text (mặc định
`~/.smarthome_app.dat` hoặc theo `STORAGE_PATH`). Chạy lần đầu sẽ
tự sinh `app_id` ngẫu nhiên.

## Đo tải (A18)

```bash
ulimit -n 4096                     # cần cho 1000 client
./build/device_sim device/devices.conf &
./build/loadtest -c 100 -n 100     # 100 client x 100 lệnh SET
./build/loadtest -c 1000 -n 100    # kịch bản đầy đủ
```

Tuỳ chọn: `-h host -p port -d DEVICE -a app_id -k password -t timeout_ms`.
Kết quả: ops/sec, p50/p95/p99 latency, % lỗi. Kết quả mẫu và so sánh
trước/sau thread pool: `docs/loadtest.md`.
