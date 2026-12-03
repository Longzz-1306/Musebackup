# Trạng thái Dự án & Hệ thống — Muse Gadget (ESP32-S3 Custom ST7789)

> Cập nhật lần cuối: **26/11/2026 — 15:13 (GMT+7)**

---

## 1. Các thay đổi & bản sửa lỗi đã thực hiện trong Firmware

### 1.1. Driver phần cứng (`board_custom_st7789.c`)
- File: `esp32/components/muse/boards/board_custom_st7789.c`
- Khớp hoàn toàn với sơ đồ nối chân trong `THIET_BI_DANG_DUNG.md`:
  - **Màn hình ST7789 SPI 8 chân (`240×240`, `SPI2_HOST`):**
    - `SCLK = GPIO 12`, `MOSI = GPIO 11`, `RST = GPIO 8`, `DC = GPIO 9`, `CS = GPIO 10`, `BL = GPIO 4` (PWM `LEDC_CHANNEL_0`, 5 kHz)
    - Xung SPI `20 MHz`, buffer DMA `20` dòng, Avatar tự căn `180 px` để hiển thị rõ trạng thái và các thành phần giao diện.
    - Di chuyển vị trí biểu tượng micro (`talk_hint`) sang góc dưới bên phải (`LV_ALIGN_BOTTOM_RIGHT, -10, -6`) để không đè vào vùng phụ đề giữa màn hình.
  - **Âm thanh I2S song công trên `I2S_NUM_0`** (16 kHz, 32-bit slot, Philips standard):
    - Dùng chung clock: `BCLK/SCK = GPIO 42`, `WS/LRC = GPIO 2`
    - **Micro INMP441** (`L/R → GND`, Left slot 0, lọc DC + gain phần mềm mặc định 30 dB): `SD/DIN = GPIO 1`
    - **Loa MAX98357A** (âm lượng mặc định mới **40%**): `DIN/DOUT = GPIO 41`
    - Đã sửa `spk_write()` bỏ `portMAX_DELAY`, chuyển sang timeout **1000 ms** (`pdMS_TO_TICKS(1000)`) và kiểm tra đủ số byte ghi (`wrote == (size_t)size`) để tránh treo cứng `voice_task` nếu DMA I2S bị kẹt.
  - **Nút nhấn BOOT (Push-to-Talk):** `GPIO 0` (active low).
  - **Báo nguồn USB (`read_power`):** Dùng `usb_serial_jtag_is_connected()` để hiển thị đúng trạng thái nguồn USB.

### 1.2. Cấu hình giao tiếp não ảo & luồng Voice → Muse → Hiển thị Text (`sdkconfig`)
- Đã cập nhật cả `esp32/devices/sdkconfig.muse-custom-st7789` và `esp32/devices/sdkconfig.espressif-s3-devkitc-1`:
  - **Sửa lỗi giao tiếp với não ảo (`"SAVED, WILL TRY AGAIN"` khi đã online):**
    - `CONFIG_SPIRAM_SPEED_80M=n` → **`CONFIG_SPIRAM_SPEED_40M=y`** (`CONFIG_SPIRAM_SPEED=40`) và **`CONFIG_SPIRAM_MEMTEST=y`**.
    - Giữ `# CONFIG_SPIRAM_XIP_FROM_PSRAM is not set`.
  - `CONFIG_MUSE_STATIC_BUFFERS_IN_PSRAM=y`: Chuyển buffer tĩnh của avatar & audio (~17 KB) sang PSRAM, nâng internal RAM trống sau khi khởi tạo UI/Audio lên **~102 KB – 112 KB**.
  - `CONFIG_MUSE_SMALL_FULL_REPLY=y` & `CONFIG_MUSE_LATIN_FONT=y`: Đã tinh chỉnh điều kiện hiển thị trong `esp32/components/muse/muse_ui.c` (`set_full_reply(s_caption_shown && mode == MUSE_MODE_SPEAKING)`):
    - Sau khi ghi âm (`LISTENING` → `THINKING`), màn hình **không còn ẩn avatar để sang màn hình chờ**, mà **giữ nguyên avatar Muse với emotion `THINKING`** (tay chống cằm, mắt ngước lên, chấm suy nghĩ, thanh tiến trình chạy và dải trạng thái gọn bên dưới).
    - Khi Muse bắt đầu trả về nội dung (`MUSE_MODE_SPEAKING`), màn hình `240×240` mới tự động chuyển sang **hiển thị văn bản toàn màn hình (`23 × 11` cột/dòng)** hỗ trợ đầy đủ dấu tiếng Việt, sau đó tự quay lại avatar khi xong lượt.
  - `CONFIG_MUSE_RESEND_NOTES=y`: Giữ bản ghi trong PSRAM nếu thực sự mất kết nối mạng và tự gửi lại khi online lại (`5s / 15s / 30s / 60s`).
  - `CONFIG_MUSE_DEFAULT_VOLUME=40`, `CONFIG_MUSE_DEFAULT_SLEEP_S=0`: Giảm âm lượng mặc định xuống 40% để tránh sụt áp 5V khi nhấn giữ `BOOT` (`GPIO 0`); giữ màn hình luôn sáng.

### 1.3. Môi trường Build, SDK Token & Nạp Firmware
- **Thư mục dự án:** `D:\MUSEAIESP` (ESP-IDF v6.0.3 tại `C:\Users\Longvip\.espressif\v6.0.3\esp-idf`).
- **SDK Token:** (`48 chars`, `sha256: 58992885`) vẫn được giữ nguyên an toàn trong `C:\Users\Longvip\.espressif\build-muse\sdkconfig.local` (cũng có bản ở `D:\MUSEAIESP\esp32\build-muse-custom-st7789\sdkconfig.local`).
- **Build & Flash:** Biên dịch tại `C:\Users\Longvip\.espressif\build-muse\muse-gadget.bin` (thời gian compile **`Nov 26 2026 14:52:45`**) và đã nạp thành công lên **`COM7`** (`Hash of data verified`).

---

## 2. Nguyên nhân & kết quả sửa lỗi giao tiếp `"SAVED, WILL TRY AGAIN"`

### Nguyên nhân gốc rễ (đã xác định từ log `COM7`)
- Trong khi kết nối **Home Link** (`link.noise_ctrl`, dùng internal SRAM với các gói heartbeat nhỏ) vẫn giữ trạng thái **Online** trên app điện thoại (`ws=up raw=up`), phiên giao tiếp **Muse Chat / Hatch** (`muse_chat_session`, stack 48 KB và toàn bộ buffer mbedTLS/Noise/chat nằm trong PSRAM) bị hỏng dữ liệu do **Octal PSRAM chạy 80 MHz không ổn định trên chip ESP32-S3 rev v0.2 này** (và trước đó tắt `CONFIG_SPIRAM_MEMTEST`).
- Hậu quả đo được trước khi sửa:
  - `esp-tls-mbedtls: read error :-0x7180` (`MBEDTLS_ERR_SSL_INVALID_MAC`) ngay sau `POST /chat/subscribe`.
  - `esp-tls-mbedtls: mbedtls_ssl_handshake returned -0x7180` / `-0x0095` (`PSA_ERROR_INVALID_SIGNATURE`) và `read error :-0x7780` (`SSL fatal alert`) mỗi khi nhấn `BOOT` mở kết nối lại.
  - Thậm chí `ppTask` cấp phát `esp_pbuf` trong PSRAM từng gặp `Guru Meditation Error: Cache error / MMU entry fault error`.
  - Vì phiên Hatch bị rớt liên tục khi nhấn `BOOT`, `muse_voice` tưởng không gửi được và báo **`"SAVED, WILL TRY AGAIN"`**.

### Kết quả kiểm tra thực tế sau khi sửa (`COM7`, Wi-Fi `long` online)

| Hạng mục kiểm tra | Trạng thái | Log / Kết quả đo thực tế |
| :--- | :---: | :--- |
| **PSRAM & Khởi động** | **Đạt** | `esp_psram: Speed: 40MHz`, `esp_psram: SPI SRAM memory test OK`, `Compile time: Nov 26 2026 14:52:45` |
| **Kết nối Link & Hatch VM** | **Ổn định 100%** | `link`: `Online` (`ws=up raw=up`), `hatch`: `Connected` tới VM `41c8d298-4ad4-4046-b7f5-aa9de9196276` (`TLS in 1919 ms`, `POST /chat/subscribe`), **0 lỗi TLS**, **0 disconnect**, **0 panic** |
| **Test chat text (`>chat=hello`)** | **Đạt** | `POST /chat/stream` → `chat/stream ack` → Muse trả lời tiếng Việt (`"Hello! Mình nghe rõ rồi, bạn muốn nói gì với mình nào?"`, `68 chars`, `complete:true`) |
| **Test Voice lượt 1 (`d` 1.5s `u`)** | **Đạt** | Ghi âm `2.08s` (`0 clipped`) → `voice note: 2.08s, 88966 byte request` → `chat/stream ack` → nhận phản hồi `assistant-msg-08812aaf... (81 chars)` → `showing message ...` trên màn hình |
| **Test Voice lượt 2 liên tiếp (`d` 1.5s `u`)** | **Đạt (Không treo)** | Ghi âm `1.62s` (`0 clipped`) → `voice note: 1.62s, 69338 byte request` → `chat/stream ack` → nhận phản hồi `assistant-msg-a7f90393... (112 chars)` → `showing message ...` trên màn hình; **không còn `"SAVED, WILL TRY AGAIN"`** |
| **Bộ nhớ & Dọn dẹp workspace** | **Sạch** | Sau các lượt test: `hb`: `int=112K/58K`, `dma=104K/58K`, `psram=5413K`; không phát sinh file test rác trong `D:\MUSEAIESP` |
| **Giao diện sau ghi âm (`muse_ui.c`)** | **Đạt** | Build tăng dần (`muse_ui.c.obj` → `muse-gadget.elf`) và nạp lại lên `COM7`; kiểm thử live (`d` 1.5s `u`): ghi âm `2.08s` (`88966 byte`) → `chat/stream ack` → nhận phản hồi `assistant-msg-cb363022... (73 chars)` → `showing message`, giữ avatar `THINKING` trong lúc chờ và không có cảnh báo LVGL |

---

## 3. Hướng dẫn sử dụng thực tế
1. Đảm bảo Wi-Fi **`long`** (hoặc Wi-Fi đã cấu hình) đang bật và màn hình báo sẵn sàng (hoặc kiểm tra qua `>status` thấy `"link":{"state":"Online"}` và `"hatch":{"state":"Connected"}`).
2. Nhấn giữ nút **`BOOT`** (`GPIO 0`) trên board > 0,6 giây để nói, sau đó thả tay.
3. Board gửi file ghi âm trực tiếp lên não ảo Muse, nhận phản hồi và hiển thị toàn màn hình dạng văn bản tiếng Việt trên ST7789 (nếu câu trả lời mất > 20 giây, màn hình hiện tạm thông báo chờ nền rồi tự cập nhật câu trả lời ngay khi Muse phản hồi xong).
