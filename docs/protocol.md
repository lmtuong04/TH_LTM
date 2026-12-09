# Giao thức smart-home (device_sim <-> smarthome_app)

TCP là luồng byte: mọi thông điệp **1 dòng**, trường cách nhau **1 dấu
cách**, không chứa dấu cách trong trường. Dòng tối đa 512 byte.
Mọi phản hồi bắt đầu bằng **mã số** + khoảng trắng + payload.

## UDP – quét thiết bị (cổng 50000)

```
→ SCAN <app_id>            (broadcast 255.255.255.255:50000)
← DEVICE <device_id> <type> <tcp_port> <name>
```

`type` ∈ `light | fan | ac`. Một datagram SCAN nhận được phản hồi
DEVICE cho **mỗi** thiết bị trong `devices.conf`.

## TCP – kết nối & điều khiển (cổng 50001)

```
→ CONNECT <device_id> <app_id> <password>
← 200 <token>                | 401 AUTH_FAILED | 404 NOT_FOUND
                              | 422 INVALID_VALUE | 429 LOCKED
```

Token ngẫu nhiên 32 hex, gắn `app_id`, **hết hạn sau 1 giờ**
(`AUTH_TOKEN_TTL`). Sai mật khẩu 5 lần liên tiếp → thiết bị bị
**khoá 5 phút** (429 LOCKED), mọi CONNECT sau đó bị từ chối kể cả
đúng mật khẩu.

```
→ INFO <device_id> <app_id> <token>
← 200 type=ac on=1 mode=cool temp=24 power=1120
```

```
→ SET <device_id> <app_id> <token> <key> <value>
     power on|off · speed 1..3 · mode cool|heat|dry · temp 18..30
← 200 power=<watts>          | 400 | 403 | 404 | 422
```

Mỗi SET hợp lệ: server **tính điện năng theo công suất cũ** trong
khoảng từ lần cập nhật trước tới hiện tại, rồi mới đặt công suất
mới và gọi lớp phần cứng (`hw_*`).

```
→ STATS <device_id> <app_id> <token> <DAY|MONTH|YEAR> <key>
     key = YYYY-MM-DD | YYYY-MM | YYYY
← 200 hours=<h> kwh=<k>      | 400 | 403 | 404 | 422
```

Giờ hoạt động và điện năng được **tách theo ngày** (giờ địa phương,
qua `localtime/mktime`), nên bật 23:00–01:00 mỗi ngày tính 1 giờ.

```
→ TIMER <device_id> <app_id> <token> ON|OFF <seconds>   (1..86400)
→ TIMER <device_id> <app_id> <token> CANCEL
← 200 OK                    | 400 | 403 | 404 | 422
```

Scheduler (1 luồng, `pthread_cond_timedwait`) quét `timer_at` của từng
thiết bị và tự gửi `power on|off` khi tới hạn.

```
→ PASSWD <device_id> <app_id> <token> <old> <new>
← 200 OK | 401 | 403 | 404 | 422 | 500
```

Đổi xong **huỷ mọi token** của app_id và ghi lại `devices.conf`
(atomic: file tạm + rename).

```
→ QUIT
```

## Mã phản hồi

| Mã | Ý nghĩa |
|---|---|
| 200 | Thành công |
| 400 | Sai cú pháp |
| 401 | Sai mật khẩu |
| 403 | Token sai / không khớp app_id |
| 404 | Không có device_id |
| 422 | Giá trị không hợp lệ |
| 429 | Bị khoá tạm vì sai mật khẩu nhiều lần |

## Công suất giả định

| Thiết bị | Trạng thái | Công suất | Phần cứng mô hình |
|---|---|---|---|
| Đèn | tắt/bật | 0/40 W | LED |
| Quạt | tắt/1/2/3 | 0/35/45/60 W | PWM 0/40/70/100% |
| Điều hòa | cool | 1000 W @26°C, +60 W/độ thấp hơn | LED RGB xanh lam + LCD |
| | heat | 1200 W @22°C, +60 W/độ cao hơn | LED RGB đỏ + LCD |
| | dry | 400 W | LED RGB xanh lục + LCD |

## Đa client & hiệu năng

TCP server dùng **thread pool 16 worker** (`TCP_WORKERS`): luồng
accept đẩy `TcpClient` vào hàng đợi, worker phục vụ. Mỗi `Device`
có `pthread_mutex_t` riêng bảo vệ trạng thái + đồng hồ điện.
Đo tải bằng `tools/loadtest.c` — xem `docs/loadtest.md`.

## Tắt an toàn

`SIGINT`/`SIGTERM` → chốt điện năng, `power off` mọi thiết bị
(GPIO/PWM về 0), lưu số liệu ra `<devices.conf>.energy`, thoát.
Khởi động lại đọc lại file đó (`persist_load`).
