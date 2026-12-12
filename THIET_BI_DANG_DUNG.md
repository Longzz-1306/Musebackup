# Tổng hợp Phần cứng Đang Sử dụng — Muse Gadget (ESP32-S3)

Tài liệu tổng hợp thông số kỹ thuật, sơ đồ nối chân và cấu hình thực tế của 4 thành phần phần cứng đang dùng trong dự án: **ESP32-S3**, **Màn hình**, **Micro**, và **Loa**.

---

## 1. Bo mạch chủ (ESP)

- **Model:** ESP32-S3 DevKitC-1 (Chip ESP32-S3 QFN56, rev v0.2)
- **CPU:** Dual-Core Xtensa LX7 @ 240 MHz
- **Bộ nhớ Flash:** 16 MB SPI Flash (chế độ DIO, 80 MHz)
- **Bộ nhớ PSRAM:** 8 MB Octal PSRAM (AP_3v3, 80 MHz)
- **Kết nối không dây:** Wi-Fi 2.4 GHz (802.11 b/g/n) & Bluetooth 5 (LE)
- **Giao tiếp máy tính:** Cổng USB Native (USB-Serial/JTAG, `VID:PID 303A:1001`, cổng hiện tại `COM7`)
- **Nút nhấn tích hợp:** Nút **BOOT** nối sẵn tại **GPIO 0** (dùng làm nút nhấn giữ để nói — Push-to-Talk)
- **LED trạng thái tích hợp:** LED RGB địa chỉ hóa (WS2812) tại **GPIO 38**
- **File cấu hình liên quan:**
  - Driver bo mạch: `components/muse/boards/board_custom_st7789.c`
  - Cấu hình ESP-IDF: `sdkconfig.esp32-s3-devkitc-1` & `devices/sdkconfig.espressif-s3-devkitc-1`

---

## 2. Màn hình (Display)

- **Loại màn hình:** Màn hình màu IPS LCD **ST7789 SPI 8 chân** (không cảm ứng)
- **Độ phân giải cấu hình:** 240 × 320 pixel (Avatar Muse 240 px, tốc độ làm tươi 40 ms/khung hình — 25 FPS)
- **Chuẩn giao tiếp:** SPI2 (`SPI2_HOST`) + điều khiển đèn nền PWM (`LEDC_CHANNEL_0`, 5 kHz)
- **Chế độ ngủ:** Đã tắt (`sleep = 0`), màn hình luôn sáng và chạy hoạt ảnh liên tục

### Sơ đồ nối chân Màn hình ST7789 → ESP32-S3

| Chân trên ST7789 | Chức năng | Chân ESP32-S3 | Ghi chú |
| :---: | :--- | :---: | :--- |
| **GND** | Mass (Nguồn âm) | **GND** | Nối chung mass toàn mạch |
| **UCC / VCC** | Nguồn dương | **3.3V** | Cấp nguồn 3.3V |
| **SCL** | SPI Clock (`SCLK`) | **GPIO 12** | Xung nhịp SPI |
| **SDA** | SPI Data (`MOSI`) | **GPIO 11** | Dữ liệu hình ảnh từ ESP32 |
| **RST** | Reset phần cứng | **GPIO 8** | Reset màn hình |
| **DC** | Data / Command | **GPIO 9** | Phân biệt lệnh / dữ liệu |
| **CS** | Chip Select | **GPIO 10** | Chọn chip SPI |
| **BL** | Backlight (Đèn nền) | **GPIO 4** | Điều khiển độ sáng bằng PWM |

---

## 3. Micro thu âm (Mic)

- **Model:** **INMP441** (MEMS Microphone kỹ thuật số chuẩn I2S)
- **Chuẩn giao tiếp:** I2S RX trên bus **`I2S_NUM_0`** (tần số lấy mẫu 16 kHz, 32-bit slot, kênh Trái — Left slot 0)
- **Độ lợi mặc định (Mic Gain):** 30 dB

### Sơ đồ nối chân Micro INMP441 → ESP32-S3

| Chân trên INMP441 | Chức năng | Chân ESP32-S3 | Ghi chú |
| :---: | :--- | :---: | :--- |
| **VDD** | Nguồn dương | **3.3V** | Chỉ dùng 3.3V |
| **GND** | Mass | **GND** | Nối chung mass |
| **L/R** | Chọn kênh Trái/Phải | **GND** | Bắt buộc nối GND để chọn kênh Trái |
| **SCK** | Bit Clock (`I2S_BCLK`) | **GPIO 42** | Dùng chung với chân `BCLK` của loa |
| **WS** | Word Select (`I2S_WS`) | **GPIO 2** | Dùng chung với chân `LRC` của loa |
| **SD** | Dữ liệu thu (`I2S_DIN`) | **GPIO 1** | Dữ liệu âm thanh vào ESP32 |

---

## 4. Loa & Mạch khuếch đại (Speaker)

- **Mạch khuếch đại:** **MAX98357A** (I2S Mono Class-D Amplifier 3W)
- **Loa:** Loa đơn 3W (trở kháng 4Ω hoặc 8Ω) nối vào 2 cọc loa `+ / -` trên mạch MAX98357A
- **Chuẩn giao tiếp:** I2S TX trên bus **`I2S_NUM_0`** (16 kHz, âm lượng mặc định 70%)

### Sơ đồ nối chân Loa MAX98357A → ESP32-S3

| Chân trên MAX98357A | Chức năng | Chân ESP32-S3 | Ghi chú |
| :---: | :--- | :---: | :--- |
| **VIN / VDD** | Nguồn dương | **5V** (hoặc 3.3V) | Khuyên dùng **5V** để âm thanh to và rõ |
| **GND** | Mass | **GND** | Nối chung mass |
| **BCLK** | Bit Clock (`I2S_BCLK`) | **GPIO 42** | Dùng chung với chân `SCK` của mic |
| **LRC** | Word Select (`I2S_WS`) | **GPIO 2** | Dùng chung với chân `WS` của mic |
| **DIN** | Dữ liệu phát (`I2S_DOUT`) | **GPIO 41** | Dữ liệu âm thanh từ ESP32 ra loa |
| **GAIN** | Độ lợi khuếch đại | **GPIO 40** | Firmware thả nổi (`GPIO_MODE_INPUT`, high-Z) = **+9 dB** (giữ headroom sạch trên `Vin 5V` ở mức `volume=100`) |
| **SD / SD_MODE** | Bật/tắt khuếch đại | **GPIO 39** | Firmware kéo `HIGH (3.3V)` khi bật loa, kéo `LOW` khi ngủ/tắt nguồn |

---

## 5. Bảng tổng hợp nhanh toàn bộ chân GPIO đã dùng

| GPIO trên ESP32-S3 | Thiết bị sử dụng | Chức năng |
| :---: | :--- | :--- |
| **GPIO 0** | Nút BOOT (tích hợp) | Nhấn giữ để nói (Push-to-Talk) |
| **GPIO 1** | Micro INMP441 (`SD`) | I2S Data In (Thu âm) |
| **GPIO 2** | Micro (`WS`) + Loa (`LRC`) | I2S Word Select (Dùng chung) |
| **GPIO 4** | Màn hình ST7789 (`BL`) | Đèn nền màn hình (PWM) |
| **GPIO 8** | Màn hình ST7789 (`RST`) | Reset màn hình |
| **GPIO 9** | Màn hình ST7789 (`DC`) | Data / Command |
| **GPIO 10** | Màn hình ST7789 (`CS`) | SPI Chip Select |
| **GPIO 11** | Màn hình ST7789 (`SDA`) | SPI MOSI |
| **GPIO 12** | Màn hình ST7789 (`SCL`) | SPI SCLK |
| **GPIO 38** | LED RGB tích hợp | Đèn báo trạng thái |
| **GPIO 39** | Loa MAX98357A (`SD`) | Bật/tắt mạch khuếch đại (`HIGH` = bật) |
| **GPIO 40** | Loa MAX98357A (`GAIN`) | Chọn độ lợi `+9 dB` (thả nổi `GPIO_MODE_INPUT`) |
| **GPIO 41** | Loa MAX98357A (`DIN`) | I2S Data Out (Phát loa) |
| **GPIO 42** | Micro (`SCK`) + Loa (`BCLK`) | I2S Bit Clock (Dùng chung) |

> [!NOTE]
> - Trên breadboard, 2 chân dùng chung (**GPIO 42** và **GPIO 2**) chỉ cần cắm dây của mic và loa vào 2 lỗ bất kỳ nằm cùng một dãy 5 lỗ nối thông với chân ESP32 tương ứng.
> - Tránh sử dụng các chân **GPIO 26–37** (dành cho Octal PSRAM), **GPIO 19–20** (USB Native) và **GPIO 43–44** (UART0).
