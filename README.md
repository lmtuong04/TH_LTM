# Smart Home – nhà mô hình điều khiển qua LAN bằng C

![CI](https://github.com/<owner>/<repo>/actions/workflows/ci.yml/badge.svg)

- `device_sim`: chạy trên Raspberry Pi trong nhà mô hình, điều khiển LED đèn, quạt mini (PWM), điều hòa (LED RGB + LCD).
- `smarthome_app`: chạy trên laptop, quét thiết bị qua UDP broadcast (cổng 50000) và điều khiển qua TCP (cổng 50001).

Kế hoạch chi tiết: [PLAN_2.md](PLAN_2.md).

## Thành viên

| Người | Phần việc |
|---|---|
| A – _tên_ | `device/`, `common/` (server, chạy trên Pi) |
| B – _tên_ | `app/` (client) + điều hòa trên mô hình |

## Build & test (Linux / WSL Ubuntu)

```bash
sudo apt install build-essential valgrind netcat-openbsd gdb gcovr

make              # bản console -> build/device_sim, build/smarthome_app
make test         # unit test
make memcheck     # unit test + Valgrind, fail neu co loi/rò bo nho
make coverage     # coverage, fail nếu < 90% (báo cáo: build/cov/coverage.html)
make HW=gpio      # bản mô hình, chỉ build trên Raspberry Pi (cần libgpiod-dev)
```

Storage của app dùng file text; `app_id` được sinh một lần từ `/dev/urandom`
và được giữ nguyên khi đọc/ghi lại model.

Chạy `build/smarthome_app` để mở menu quản lý nhà/phòng. Dữ liệu được lưu vào
`app.dat` khi thoát; menu nhận lựa chọn và tên qua `fgets`.
Menu 11 điều khiển bật/tắt đèn và quạt, đồng thời đặt tốc độ quạt từ 1 đến 3;
menu 12 xem trạng thái và công suất thiết bị. Thiết bị cần được kết nối trước ở
menu 9. Điều hòa chưa được hỗ trợ trong menu điều khiển này.

TCP client B4 nằm trong `app/client.c`: `client_connect()` dùng `getaddrinfo`
và đặt timeout nhận dữ liệu bằng `SO_RCVTIMEO`; `client_send()`,
`client_recv()` và `client_exchange()` gửi/nhận một dòng theo giao thức.
Các API B11 `client_send_set()`, `client_get_info()` và `client_get_stats()`
hỗ trợ lệnh điều khiển, thông tin thiết bị và thống kê.

## Cấu trúc

```
common/   giao thức, tiện ích dùng chung
device/   mô phỏng thiết bị + lớp phần cứng (hw_console.c / hw_gpio.c)
app/      ứng dụng người dùng (model, lưu trữ, client, menu)
tests/    unit test (make test)
tools/    đo tải, kiểm tra giờ commit
docs/     giao thức, sơ đồ nối dây, kết quả đo tải
```

## Quy ước Git

- Nhánh `feature/<tên>`, mở PR, người kia review; merge bằng **Rebase and merge** hoặc **merge commit** (không Squash).
- Commit: `feat|fix|test|docs|chore|perf(<device|app|common|hw>): ...`
- Hai commit trên toàn repo cách nhau ≥ 30 phút; trong giai đoạn chuyển tiếp, CI chỉ cảnh báo vi phạm khoảng cách; `git config user.email` trùng email GitHub.
- Cài hook kiểm tra khoảng cách commit một lần:
  `ln -sf ../../tools/pre-commit .git/hooks/pre-commit`
- Kiểm tra tối thiểu 5 commit của toàn repository trong 7 ngày gần nhất bằng `tools/check_commits.sh`.
- Khoảng cách 30 phút chỉ được áp dụng từ commit bật chính sách trở đi; các commit lịch sử trước đó không bị kiểm tra lại.
