# Sơ đồ nối dây nhà mô hình (Raspberry Pi)

Số chân theo **BCM**. Nguồn motor **riêng 5V**, chung GND với Pi.
GPIO chỉ chịu 3.3V / ~16 mA — **không** cấp motor trực tiếp từ GPIO.

| Thiết bị | Chân Pi | Nối tới |
|---|---|---|
| LIGHT-01 phòng khách | GPIO17 | 220 Ω → LED trắng → GND |
| LIGHT-02 phòng ngủ | GPIO27 | 220 Ω → LED trắng → GND |
| LIGHT-03 bếp | GPIO22 | 220 Ω → LED trắng → GND |
| FAN-01 | GPIO18 (PWM0) | Cực G của MOSFET IRLZ44N (qua 220 Ω) |
| AC-01 đỏ | GPIO5 | 220 Ω → chân R của LED RGB |
| AC-01 lục | GPIO6 | 220 Ω → chân G của LED RGB |
| AC-01 lam | GPIO13 | 220 Ω → chân B của LED RGB |
| LCD 1602 I2C | GPIO2 (SDA), GPIO3 (SCL), 3V3/5V, GND | Module PCF8574 (địa chỉ thường 0x27) |

## Quạt (MOSFET + motor DC 5V)

```
+5V ngoài ──┬── motor ──┬── D (MOSFET IRLZ44N)
            └─◄ 1N4007 ─┘   S ── GND chung (nối với GND Pi)
GPIO18 ── 220Ω ── G
```

- Diode 1N4007 song song motor (chống điện áp ngược).
- PWM qua `/sys/class/pwm/pwmchip0` (GPIO18→pwm0, GPIO13/19→pwm1),
  period 1 ms (1 kHz), duty = `hw_fan_duty_percent()`.
- Bật I2C + PWM trong `/boot/firmware/config.txt`:
  `dtparam=i2c_arm=on` và `dtoverlay=pwm,pin=18,func=2`

## Điều hoà mô phỏng

- LED RGB **cathode chung → GND**, mỗi màu qua 220 Ω.
- `hw_ac_color()`: cool → xanh lam, heat → đỏ, dry → xanh lục.
- LCD hiện `COOL 24C` / `HEAT 28C` / `DRY` qua `lcd_i2c.c` (I2C).

## Kiểm tra trước khi chạy code

```bash
gpiodetect                     # thấy gpiochip0 (Pi5: gpiochip4)
gpioset gpiochip0 17=1         # LED LIGHT-01 sáng
i2cdetect -y 1                 # thấy 0x27 (LCD)
cat /sys/class/pwm/pwmchip0/export 2>/dev/null || echo 0 | sudo tee /sys/class/pwm/pwmchip0/export
```

`devices.conf` map id → chân BCM (cột gpio cuối mỗi dòng).
