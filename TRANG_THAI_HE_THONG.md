# Trạng thái Dự án & Hệ thống — Muse Gadget (ESP32-S3 Custom ST7789)

> Cập nhật lần cuối: **04/12/2026 — 20:18 (GMT+7)**

---

## 1. Các thay đổi & bản sửa lỗi đã thực hiện trong Firmware

### 1.1. Driver phần cứng (`board_custom_st7789.c`)
- File: `esp32/components/muse/boards/board_custom_st7789.c`
- Khớp hoàn toàn với sơ đồ nối chân trong `THIET_BI_DANG_DUNG.md`:
  - **Màn hình ST7789 SPI 8 chân (`240×240`, `SPI2_HOST`):**
    - `SCLK = GPIO 12`, `MOSI = GPIO 11`, `RST = GPIO 8`, `DC = GPIO 9`, `CS = GPIO 10`, `BL = GPIO 4` (PWM `LEDC_CHANNEL_0`, 5 kHz)
    - Xung SPI `20 MHz`, buffer DMA `20` dòng, Avatar tự căn `180 px` để hiển thị rõ trạng thái và các thành phần giao diện.
    - Di chuyển vị trí biểu tượng micro (`talk_hint`) sang góc dưới bên phải (`LV_ALIGN_BOTTOM_RIGHT, -10, -6`) để không đè vào vùng phụ đề giữa màn hình.
  - **Âm thanh I2S song công trên `I2S_NUM_0`** (16 kHz, chuẩn `I2S_DATA_BIT_WIDTH_32BIT`, `I2S_MCLK_MULTIPLE_512`, Philips standard, DMA `6 × 160` frames = **60 ms** vòng TX/RX; `spk_write()` dịch trái `((int32_t)in[i]) << 16`, `mic_read()` dịch phải `buf[i] >> 16` để tránh lỗi đệm bit `16-in-32` của ESP32-S3 TX và chống hụt DMA khi chạy AEC):
    - Dùng chung clock: `BCLK/SCK = GPIO 42`, `WS/LRC = GPIO 2`
    - **Micro INMP441** (`L/R → GND`, Left slot 0, lọc DC + `MIC_GAIN_OFFSET_DB = 15` → mức mặc định `30 dB` tương đương **15 dB thực tế**, hạ nền ồn phòng xuống ~`-27,5 dBFS` để VAD phía server cắt lượt nhanh & dứt khoát hơn): `SD/DIN = GPIO 1`
    - **Loa MAX98357A** (âm lượng mặc định & NVS đã nâng lên mức tối đa **100%**): `DIN/DOUT = GPIO 41`, **`SD = GPIO 39`** (`init()` kéo `LOW` trước `phy_init` rồi `audio_power()` kéo `HIGH` 3.3V khi bật loa, kéo `LOW` khi tắt nguồn/nghỉ), **`GAIN = GPIO 40`** (kéo `LOW` = **+12 dB**, mức gain phần cứng cao nhất điều khiển qua GPIO trên MAX98357A). `init()` cũng giữ đèn nền `LCD_BL` (`GPIO 4`) ở `LOW` cho tới khi `display_start()` chạy để giảm dòng đỉnh khi hiệu chuẩn Wi-Fi.
    - Đã sửa `spk_write()` bỏ `portMAX_DELAY`, chuyển sang timeout **1000 ms** (`pdMS_TO_TICKS(1000)`) và kiểm tra đủ số byte ghi (`wrote == (size_t)size`) để tránh treo cứng `voice_task` nếu DMA I2S bị kẹt.
    - Đã sửa tràn buffer log trong `muse_audio_loopback_test()` (`esp32/components/muse/muse_audio.c`: mở rộng `char line[384]` và giới hạn chỉ số `len`).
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
  - `CONFIG_MUSE_DEFAULT_VOLUME=100`, `CONFIG_MUSE_DEFAULT_SLEEP_S=0`: Đưa âm lượng loa mặc định lên mức tối đa **100%** (kết hợp `MAX98357A GAIN=GPIO40 LOW` **+12 dB**); giữ màn hình luôn sáng.
  - **Chống sụt áp Wi-Fi trên cổng USB / Hub:** **`CONFIG_ESP_PHY_MAX_WIFI_TX_POWER=10`** (giới hạn công suất phát Wi-Fi ở 10 dBm / ~10 mW kèm **`CONFIG_ESP_PHY_REDUCE_TX_POWER=y`** và tắt `LCD_BL`/`AMP_SD` trong `init()` trước `phy_init` để giảm tối đa dòng đỉnh khi khởi động).
  - **Chế độ gọi điện trực tiếp (Realtime Voice Call):**
    - `CONFIG_MUSE_REALTIME_VOICE=y` (mặc định `CONFIG_MUSE_REALTIME_VOICE_APP_ID="hatch-web"`), **`CONFIG_MUSE_REALTIME_VOICE_GREETING=n`** (nghe ngay lập tức khi bấm `BOOT`, không mất 5–8 giây chờ câu chào).
    - `CONFIG_MUSE_REALTIME_VOICE_IDLE_S=300` (im lặng 5 phút mới tự cúp), `CONFIG_MUSE_REALTIME_VOICE_MAX_S=7200` (tối đa 2 giờ mỗi cuộc gọi, phụ thuộc giới hạn phía máy chủ).
    - **Gọi thoại thuần âm thanh ra loa (không vẽ text trên màn hình TFT trong lúc gọi):**
      - `esp32/components/muse/muse_voice_call.cpp`: đặt `s_caption_tft = false` cho chế độ gọi hands-free để bỏ qua giải mã/nhả chữ lên màn hình TFT (chỉ log serial khi kết thúc câu để chẩn đoán), dồn toàn bộ CPU cho luồng mic 1:1 và phát loa trực tiếp.
      - `esp32/components/muse/muse_ui.c`: thêm `!muse_voice_in_call()` vào `set_full_reply()`, giữ nguyên avatar Muse mượt trên màn hình suốt cuộc gọi (Voice Note giữ nút `BOOT` vẫn hiển thị text tiếng Việt toàn màn hình bình thường).
      - `esp32/components/muse/muse_voice.c`: khôi phục `caption_until = now + 600000` (600 ms đồng bộ theo loa, không giữ 8 giây như chế độ đọc chữ).
    - **Khử vọng phần mềm song công toàn phần (ESP-SR Software AEC — cho phép nói chen trực tiếp khi Muse đang nói):**
      - `esp32/devices/sdkconfig.muse-custom-st7789`, `esp32/devices/sdkconfig.espressif-s3-devkitc-1`: bật **`CONFIG_MUSE_VOICE_SOFTWARE_AEC=y`**, **`CONFIG_MUSE_VOICE_AEC_REF_DELAY_CHUNKS=2`** (`40 ms` tham chiếu đồng bộ với vòng I2S DMA `60 ms` trong cửa sổ 128 ms của bộ lọc thích ứng `filter_length=4`).
      - `esp32/components/muse/muse_voice.c` & `muse_aec.c`: bật `muse_aec_start()` cho cuộc gọi hands-free (giữ mic mở song song khi loa đang phát để gửi phần giọng nói đã lọc tiếng vọng thẳng lên VAD phía server mà không bị khóa mic 260 ms như half-duplex), dùng **`AEC_MODE_FD_LOW_COST`** (`AEC_PSRAM_CAPS`, 3 buffer làm việc 1 KB ưu tiên SRAM nội có fallback PSRAM) chạy trên **worker task bất đồng bộ `muse_aec` (ưu tiên 6 trên Core 1, dưới `voice_task` ưu tiên 7 và trên `UI` ưu tiên 5)** giao tiếp qua SPSC ring không khóa `4` slot để `voice_task` luôn giữ nhịp I2S TX/RX 20 ms (`longest_loop_ms=21`, không còn kẹt DMA gây rè loa/rớt mic), tăng stack `voice_task` trong PSRAM lên `10240` bytes khi bật AEC, bổ sung log `software AEC stats: ... drops %lu/%lu` và luôn bật `playback timing: longest_loop_ms=%u longest_write_gap_ms=%u empty_in_tail=%u write_errors=%u`.
      - `esp32/components/muse/muse_voice_call.cpp`: khôi phục jitter buffer mở tiếng `v_buffering` lên **`60 ms`** (`60000 us`) để tránh zero-padding ở các gói đọc thiếu đầu lượt nói gây tiếng tách/rè.
    - **Tối ưu độ trễ gọi điện Realtime đạt tốc độ 1:1 thời gian thực:**
      - `esp32/components/muse/muse_chat_session.cpp`: bật **`TCP_NODELAY`** trên socket kết nối VM, thay `ws_send_binary()` (từng xé gói frame audio 40 ms thành nhiều `esp_tls_conn_write()` nhỏ lẻ) bằng **`ws_send_frame_inplace()`** gửi toàn bộ khung WebSocket trong **1 TLS record duy nhất** (gom cả pong trả lời), dùng cơ chế xả burst downlink theo thời gian trong `poll_socket()` khi đang gọi (`limit=16` frame hoặc tối đa `25 ms` mỗi lượt sau `budget >= 1`) để không tích tụ backlog nhận về mà vẫn không làm nghẽn mic, và hạ `hatch_task` wait xuống `1 ms`.
      - `esp32/devices/sdkconfig.muse-custom-st7789`, `esp32/devices/sdkconfig.espressif-s3-devkitc-1`: bật **`CONFIG_MBEDTLS_HARDWARE_AES=y`**, **`CONFIG_HOMEHUB_FAST_GCM=y`** (`DEFAULT_MODE=2`, `G8_TABLES=4`, `BOUNCE_BYTES=2048`), và **`CONFIG_MBEDTLS_COMPILER_OPTIMIZATION_PERF=y`** — hạ tải CPU mã hóa AES-GCM trên mỗi khung audio, xóa sạch tình trạng nghẽn `hatch_task` và rớt chunk mic (`mic_drop`: `95 → 0`).
      - `esp32/components/muse/muse_voice_call.cpp`: lọc bỏ các gói silent keepalive nhàn rỗi (khi quá `400 ms` kể từ gói có âm thanh cuối `s_last_audible_us`) trước khi đẩy vào ring buffer loa `s_out`, hạ jitter buffer `v_buffering` xuống `20 ms`, khi bật `CONFIG_MUSE_SMALL_FULL_REPLY` (hoặc khi tắt loa) `reveal_caption()` hiển thị chữ phản hồi tức thì và gọi `pump_caption(now_us())`, bỏ qua decode base64/resample 24→16 kHz trong `play()` khi `speaker=0`, đồng thời bổ sung log mốc từng lượt nói (`call speech_started`, `call speech_stopped`, `call response_created`, `call audio start (queued=%u ms)`, `call reply start (+... ms from live)`, `... ms mic sent`).
      - `esp32/components/muse/muse_voice.c`: gọi `muse_wifi_keep_awake(true/false)` suốt thời gian gọi (không gọi `muse_link_ble_quiet` từ `voice_task` vì stack của `voice_task` đặt trên PSRAM sẽ chạm NVS/flash gây panic khi khôi phục BLE).
    - **Hiển thị phản hồi chữ tiếng Việt toàn màn hình trong lúc gọi (`IN A CALL`):**
      - `esp32/components/muse/muse_voice_call_core.c`: nhận cả `response.output_audio_transcript.*`, `response.audio_transcript.*`, `response.output_text.*` và `response.text.*`.
      - `esp32/components/muse/muse_voice_call.cpp`: khi bật `CONFIG_MUSE_SMALL_FULL_REPLY`, mở rộng `EV_TEXT=400` (hàng đợi `s_events` nằm trong PSRAM) và kích thước trang caption `CALL_CAPTION_PAGE=220` bytes (giữ trang `1,5 giây` trước khi sang trang kế tiếp), kèm log chẩn đoán `call heard` / `call reply`.
      - `esp32/components/muse/muse_voice.c`: dùng `static char text[MUSE_CAPTION_MAX]` (không còn bị cắt ở 95 byte), xóa dòng trạng thái cũ khi bắt đầu câu trả lời (`EV_REPLY_START`), và giữ văn bản toàn màn hình đủ lâu (**8 giây** với `EV_REPLY`) để người dùng đọc rõ ngay cả khi loa chưa phát tiếng (mic vẫn tự mở lại bình thường ngay sau khi kết thúc lượt âm thanh).

### 1.3. Môi trường Build, SDK Token & Nạp Firmware
- **Thư mục dự án:** `D:\MUSEAIESP` (ESP-IDF v6.0.3 tại `C:\Users\Longvip\.espressif\v6.0.3\esp-idf`).
- **SDK Token:** (`48 chars`, `sha256: 58992885`) vẫn được giữ nguyên an toàn trong `C:\Users\Longvip\.espressif\build-muse\sdkconfig.local` (cũng có bản ở `D:\MUSEAIESP\esp32\build-muse-custom-st7789\sdkconfig.local`).
- **Build & Flash:** Biên dịch (`I2S 32-bit` + `AEC_MODE_FD_LOW_COST` worker bất đồng bộ ưu tiên 6 / `voice_task` ưu tiên 7 + `v_buffering=60 ms` + `CONFIG_MUSE_DEFAULT_VOLUME=100` + `TX_POWER=10 dBm`) ra `C:\Users\Longvip\.espressif\build-muse\muse-gadget.bin` (`2,297,856` bytes, `1,521,780` compressed, đã nạp thành công lên **`COM7`** với `Hash of data verified`). Trạng thái NVS hiện tại: **`speaker=true`**, **`volume=100`**, `mic_gain=30`.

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
| **Gọi điện trực tiếp (`CONFIG_MUSE_REALTIME_VOICE`)** | **Đạt 100%** | Kiểm thử tap `BOOT` (`0.12s`) trên `COM7`: `POST /voice/realtime` → **`HTTP 200` sau 769 ms** → **`live` sau 1989 ms**; tap cúp máy (`POST /voice/end-call`) → `end-call confirmed`, phát **`75 audio frames played, 0 dropped, 0 bad audio`**, 0 lỗi TLS/panic |
| **Hiển thị text tiếng Việt toàn màn hình trong cuộc gọi & ổn định VAD/Wi-Fi** | **Đạt** | Wi-Fi TX `13 dBm` (**0 brownout, 0 panic** trên hub USB); tại mức khuếch đại thực tế `18 dB` (`task-967`), `speech_stopped` kích hoạt chuẩn → nhận đủ `response.output_audio_transcript.delta/done` → `call reply (49 B): Good morning, Long, great to chat with you again.` → `response done: completed`; sau khi đặt `MIC_GAIN_OFFSET_DB=12` + `mic_gain=30` (`task-990`), `self-test @ 18 dB: mic L -34.5 dBFS (peak 2533)`, `POST /voice/realtime` `HTTP 200` → `live after 1194 ms`, không tự kích nhầm VAD khi phòng im lặng |
| **Điều khiển chân `SD` & `GAIN` cho MAX98357A** | **Đạt** | Build tăng dần & nạp `COM7` (`2,232,320` bytes, `Hash of data verified`); boot log xác nhận `board: amp: MAX98357A SD=GPIO39 (ON), GAIN=GPIO40 (LOW, 12 dB)`, `audio ready: 16000 Hz, 2 ch, vol 40, mic gain 30 dB`, `self-test: capture 16133 Hz, playback 16156 Hz`, `0` brownout |
| **Tối ưu tối đa độ trễ nói chuyện (`GREETING=n`, `budget=2`, `wait_ms=1`, `pump_caption` tức thì, bỏ decode khi `speaker=0`, tail `180 ms`, `OFFSET=15 dB`)** | **Đạt 99,1% (1:1)** | `link.fast_gcm: self-test against ESP-IDF's GCM passed`, `self-test @ 30 dB: mic L -27.5 dBFS (peak 5756)`. Kiểm thử cuộc gọi 10,13s (`speaker=0`, `task-1326`): `HTTP 200` → `live after 2035 ms` (nghe ngay, không tốn 5–8s chờ chào) → gửi **`10040 ms / 10,13s (99,1%)`**, `0 audio frames played`, `0 dropped`, `end-call confirmed` sau `1,65s`, **0 panic, 0 brownout** |
| **Chế độ gọi thoại thuần âm thanh ra loa (tắt text TFT khi gọi, `speaker=1`)** | **Đạt 98,8% (1:1)** | Đã bật `s_caption_tft=false` & `!muse_voice_in_call()` trên `set_full_reply()`. Kiểm thử trên `COM7` (`task-1369`, `speaker: true`): `HTTP 200` sau `656 ms` → `live after 1805 ms` → cuộc gọi 10,16s gửi **`10040 ms mic sent`**, phát **`190 audio frames played, 0 dropped, 0 bad audio`**, `end-call confirmed`, **0 panic, 0 brownout, 0 lỗi LVGL** |
| **Xóa backlog loa khi gọi (`s_last_audible_us` lọc keepalive im lặng `> 400 ms`, `poll_socket` `16` frame/`25 ms`, `v_buffering=20 ms`)** | **Đạt 98,9% (1:1)** | Kiểm thử thực tế trên `COM7` (`task-1407`, `speaker=true`, `volume=40`, `mic_gain=30`): `link.fast_gcm: self-test against ESP-IDF's GCM passed`, `POST /voice/realtime` → `HTTP 200 after 578 ms` → `live after 1842 ms`; trong 10,19s gọi yên tĩnh: **`0 audio frames played` (xóa sạch 190 frame im lặng tồn trước đó)**, **`10080 ms mic sent` (98,9% 1:1)**, **`0 dropped, 0 bad audio`**, `end-call confirmed`, **0 panic, 0 brownout** |
| **Gọi full-duplex Software AEC (nói chen được khi Muse đang nói) + I2S DMA `4×160` (`40 ms`) + `v_buffering=10 ms`** | **Đạt 99,5% (1:1)** | Kiểm thử trực tiếp trên `COM7` (`task-1534`): `self-test: capture 15982 Hz, playback 15999 Hz (expected 16000)`, `muse_aec: software AEC ready: reference delay 20 ms`, `HTTP 200 after 737 ms` → `live after 1570 ms`; heap khi đang gọi + chạy AEC: `int=84K/31K min=60K dma=76K/31K psram=4919K`; trong ~10,65s live gửi **`10600 ms mic sent` (99,5% 1:1)**, **`0 audio frames played, 0 dropped, 0 bad audio`**, `end-call confirmed`, **0 panic, 0 brownout, 0 lỗi `esp-aes`** |
| **Sửa triệt để rè loa & mất câu sau `"hello"` (I2S 32-bit + `AEC_MODE_FD_LOW_COST` bất đồng bộ Prio 6/`voice_task` Prio 7 + `v_buffering=60 ms`)** | **Đạt 99,6% (1:1), 0 drop** | Loopback `COM7` ở `vol=100`: `gain 30` giảm độ lệch méo hài từ `21,2 dB` (`1000:-25 \| peak -3,8 dBFS`) xuống **`8,8 dB`** (`1000:-28 \| peak -19,2 dBFS`), `gain 0` từ `22,4 dB` xuống **`9,1 dB`**. Cuộc gọi live `COM7` (`task-1925`, `volume=100`): `software AEC ready (psram, low-cost FD, async): reference delay 40 ms`; gửi **`10560 ms mic sent`** (`~99,6%` trong ~`10,6s` live), **`longest_loop_ms=21`**, **`write_errors=0`**, **`software AEC stats: 385 frames, avg 20.67 ms, max 29.11 ms, drops 0/0`** (thay cho nghẽn đồng bộ `avg 23,50 ms / max 34,51 ms` trước đó); heap khi gọi `int=66K/20K psram=4931K`, MP3 selftest `58752 samples (3.67 s) in 525 ms`, **0 panic, 0 brownout, 0 lỗi `dl rfft` / `esp-aes`** |

---

## 3. Hướng dẫn sử dụng thực tế
1. Đảm bảo Wi-Fi **`long`** (hoặc Wi-Fi đã cấu hình) đang bật và màn hình báo sẵn sàng (hoặc kiểm tra qua `>status` thấy `"link":{"state":"Online"}` và `"hatch":{"state":"Connected"}`).
2. **Gọi điện trực tiếp (Realtime Voice Call):** Bấm nhanh nút **`BOOT`** (`GPIO 0`) 1 lần để bắt đầu gọi nói chuyện liên tục (có thể **nói chen trực tiếp** ngay khi Muse đang trả lời nhờ Software AEC); bấm nhanh **`BOOT`** thêm 1 lần nữa để cúp máy.
3. **Gửi Voice Note như cũ:** Nhấn giữ nút **`BOOT`** > 0,6 giây để nói, sau đó thả tay; màn hình giữ avatar `THINKING` trong lúc chờ và chuyển sang hiển thị text tiếng Việt khi Muse bắt đầu trả lời.
