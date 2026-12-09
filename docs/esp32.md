# Nạp code ESP32 bằng ESP-IDF (WSL Ubuntu)

Hướng dẫn build & nạp firmware ESP32 (WiFi AP + webserver điều khiển đèn,
GPIO26) từ WSL dùng `idf.py`.

## 0. Chuẩn bị project

Tạo cấu trúc tối thiểu (hoặc dùng project ESP-IDF đã `idf.py create-project`):

```
smart_lamp/
├── CMakeLists.txt
├── sdkconfig.defaults
└── main/
    ├── CMakeLists.txt
    └── main.c          # <- code smart lamp của bạn
```

`CMakeLists.txt` (gốc):

```cmake
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(smart_lamp)
```

`sdkconfig.defaults`:

```
CONFIG_IDF_TARGET="esp32"
CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y
```

`main/CMakeLists.txt`:

```cmake
idf_component_register(SRCS "main.c" INCLUDE_DIRS ".")
```

Copy code smart lamp vào `main/main.c`.

## 1. ESP-IDF trong WSL

```bash
# mỗi lần mở terminal WSL (hoặc thêm vào ~/.bashrc)
. ~/esp/esp-idf/export.sh
idf.py --version    # phải ra ESP-IDF v5.x
```

## 2. Cho WSL thấy cổng USB-serial  <-- QUAN TRỌNG

WSL2 không tự thấy `/dev/ttyUSB0`. Chọn 1 trong 2 cách:

### Cách A: usbipd-win (khuyên dùng, nạp ngay trong WSL)

Trên **PowerShell Windows** (Admin):

```powershell
winget install usbipd          # nếu chưa có
usbipd list                    # tìm busid của board, VD: 2-1 "USB Serial Device" hoặc CP210x/CH340
usbipd bind --busid 2-1        # chỉ làm 1 lần
usbipd attach --wsl --busid 2-1
```

Trong **WSL**:

```bash
ls /dev/ttyUSB* /dev/ttyACM*   # phải thấy thiết bị
sudo usermod -aG dialout $USER # quyền đọc cổng (đăng nhập lại sau đó)
# nếu vẫn Permission denied:
echo 'SUBSYSTEM=="tty", GROUP="dialout", MODE="0660"' | sudo tee /etc/udev/rules.d/99-esp32.rules
sudo udevadm control --reload-rules
```

### Cách B: nạp từ Windows (đơn giản hơn, không cần usbipd)

Cài ESP-IDF cho Windows (installer từ espressif.com hoặc `git clone` +
`install.bat` + `export.bat`), mở **ESP-IDF PowerShell** rồi `cd` tới
project và chạy `idf.py` như mục 3 — cổng sẽ là `COMx`.

## 3. Build và nạp

```bash
cd /path/to/smart_lamp   # trong WSL

idf.py set-target esp32   # lần đầu, sinh sdkconfig
idf.py build              # build -> build/smart_lamp.bin

idf.py -p /dev/ttyUSB0 flash monitor   # nạp + mở log
# hoặc tách riêng:
idf.py -p /dev/ttyUSB0 flash
idf.py -p /dev/ttyUSB0 monitor
```

Lệnh hay dùng:

| Lệnh | Tác dụng |
|---|---|
| `idf.py build` | biên dịch |
| `idf.py -p PORT flash` | nạp firmware |
| `idf.py -p PORT monitor` | xem log (thoát: `Ctrl+]`) |
| `idf.py erase-flash` | xoá sạch flash (khi lỗi bootloop) |
| `idf.py size` | xem dung lượng RAM/flash |
| `idf.py reconfigure` | mở menuconfig |

Trên Windows (Cách B): thay `/dev/ttyUSB0` bằng `COM3` (xem số COM trong
Device Manager).

## 4. Kiểm tra sau khi nạp

1. Mở monitor, reset board (`EN`), phải thấy:

   ```
   I (xxx) SMART_LAMP: Khoi dong he thong dieu khien den
   I (xxx) SMART_LAMP: WiFi SSID: ESP32-DieuKhien
   I (xxx) SMART_LAMP: Truy cap: http://192.168.4.1
   ```

2. Điện thoại/laptop bắt WiFi **ESP32-DieuKhien** / pass `12345678`.
3. Mở trình duyệt → `http://192.168.4.1` → bấm BAT/TAT ĐÈN.
4. Đèn nối GPIO26 ↔ GND (qua trở phù hợp).

## 5. Lỗi thường gặp

| Lỗi | Cách sửa |
|---|---|
| `could not open port /dev/ttyUSB0` | chưa attach usbipd / sai cổng — `ls /dev/ttyUSB*`, `usbipd list` |
| `Permission denied` | `sudo usermod -aG dialout $USER` rồi logout/login WSL |
| `warning: ESP32 chip not responding` / bootloop | giữ `BOOT` khi reset, hoặc `idf.py erase-flash` rồi flash lại |
| Monitor ra ký tự rác | sai baud — code mặc định 115200, giữ nguyên |
| WiFi AP không thấy | xem log monitor, kiểm tra `esp_wifi_start()` trả lỗi gì |
| `idf.py: command not found` | chưa `. ~/esp/esp-idf/export.sh` |
