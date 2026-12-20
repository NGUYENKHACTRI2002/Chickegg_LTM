# Mô phỏng điều khiển hệ thống nuôi gà lấy trứng tự động (IT4062)

Ứng dụng gồm **2 chương trình** viết bằng C (Linux, chỉ dùng socket BSD + epoll, không thư viện ngoài):

| Chương trình | Vai trò |
|---|---|
| `chicken_sim` | Mô phỏng chuồng nuôi: môi trường (nhiệt độ, độ ẩm, trứng) và 7 loại thiết bị. Mỗi thiết bị có ID duy nhất, cổng TCP riêng; chung 1 cổng UDP để nhận lệnh quét. |
| `chicken_ctl` | Chương trình điều khiển cho người dùng: ID ứng dụng ngẫu nhiên, quản lý chuồng nuôi, quét/thêm/kết nối thiết bị, đổi mật khẩu, bật/tắt, thiết lập thông số, điều khiển trực tiếp, xem log. |

## 1. Build và chạy nhanh

```bash
make                       # build/chicken_sim, build/chicken_ctl, build/loadtest
bash tools/demo.sh         # demo tự động toàn bộ luồng (quét → thêm → kết nối → điều khiển → log)
```

Chạy thủ công (2 terminal):

```bash
# Terminal 1: mô phỏng, tua nhanh thời gian x60 (1 giây thật = 1 phút mô phỏng)
build/chicken_sim --scan-port 9000 --base-port 9100 --speed 60 --temp 33 --start-hour 13
#   thêm tùy chọn: --fans 2 --set fan.tmax=30 --set feeder.times=07:00,18:00 --password abc123 --logdir logs

# Terminal 2: điều khiển (mật khẩu mặc định của thiết bị: 123456)
build/chicken_ctl --scan-ip 127.0.0.1          # nhiều máy cùng mạng LAN: bỏ --scan-ip (mặc định broadcast)
> farm add chuong1 hens=200 location="Khu A"
> scan
> add 1          # thêm thiết bị số 1 trong kết quả quét vào chuồng hiện hành
> connect FAN-xxxxxxxx            # hỏi mật khẩu (không hiện ký tự)
> set FAN-xxxxxxxx tmax=31 tp1=27
> help
```

Có thể chạy không tương tác: `build/chicken_ctl -e "scan" -e "add 1" ...` (mã thoát ≠ 0 nếu có lệnh lỗi).

## 2. Kiến trúc

```
 chicken_ctl (người dùng)                         chicken_sim (1 tiến trình, 1 luồng, epoll)
 ┌──────────────────────┐   UDP "SCAN <app_id>"   ┌───────────────────────────────────────────┐
 │ ctl.c   lệnh CLI     │ ──────────────────────► │ UDP :scan_port ─► "DEVICE <id> <loại> <cổng>" │
 │ farm.c  chuồng, lưu   │ ◄────────────────────── │                                           │
 │ cfclient.c quét+TCP   │   TCP, giao thức dòng   │ TCP :cổng_thiết_bị_i  ──► device.c        │
 └──────────────────────┘ ◄─────────────────────► │ timerfd ─► sim_tick ─► env.c (môi trường) │
                                                  └───────────────────────────────────────────┘
```

| Tệp | Nội dung |
|---|---|
| `src/linebuf.c` | **Xử lý truyền dòng**: gom byte TCP thành dòng hoàn chỉnh (nửa dòng, nhiều dòng/gói, CRLF, dòng quá dài) |
| `src/simnet.c` | **Vào/ra socket trên server**: epoll level-triggered; UDP + N listener TCP + timerfd + eventfd; hàng đợi ghi (EPOLLOUT), ngắt client đọc quá chậm, giới hạn kết nối, chống hết fd (EMFILE) |
| `src/auth.c` | **Xác thực**: mật khẩu, token ngẫu nhiên 128-bit (`getrandom`) gắn với ID ứng dụng, thu hồi khi đăng nhập lại/đổi mật khẩu, khóa 30 s sau 5 lần sai |
| `src/device.c` | 7 loại thiết bị, bộ xử lý lệnh, tự điều khiển theo ngưỡng (có trễ), lịch ăn/uống, nhật ký |
| `src/env.c`, `src/sim.c` | Môi trường dùng chung và "thế giới" mô phỏng (quạt làm mát, đèn sưởi làm nóng, phun sương tăng ẩm, gà đẻ trứng, dao động ngày-đêm) |
| `src/cfclient.c` | Thư viện client: quét UDP, TCP có timeout, đọc dòng |
| `src/farm.c`, `src/ctl.c` | Quản lý chuồng (lưu tệp nguyên tử) và trình thông dịch lệnh |

## 3. Giao thức

UDP (quét): `SCAN <app_id>` → mỗi thiết bị trả 1 datagram `DEVICE <id> <loại> <cổng_tcp>`.

TCP, mỗi yêu cầu 1 dòng, phản hồi bắt đầu bằng `OK` hoặc `ERR <MÃ> <mô tả>`:

| Lệnh | Ý nghĩa |
|---|---|
| `PING` | → `PONG` |
| `CONNECT <app_id> <mật_khẩu>` | Đúng mật khẩu → `OK token=<32 hex> id=.. type=.. state=.. <thông số>`; sai → `ERR AUTH`; bị khóa → `ERR LOCKED` |
| `GET <token>` | Thông tin và thông số thiết bị |
| `ON/OFF <token>` | Bật/tắt (quạt/đèn/phun chuyển sang chế độ `MANUAL`; máy ăn/uống: bật/tắt lịch) |
| `SET <token> k=v ...` | Thiết lập **nguyên tử** (một khóa sai thì không áp dụng khóa nào) |
| `FEED/WATER <token> [lượng]` | Điều khiển trực tiếp máy cho ăn / cho uống, độc lập với lịch |
| `RESET <token>` | Máy đếm trứng: thu trứng, đặt lại bộ đếm |
| `LOG <token> [n]` | `OK k` rồi k dòng nhật ký |
| `PASSWD <token> <cũ> <mới>` | Đổi mật khẩu; mọi phiên khác bị thu hồi |
| `DISCONNECT <token>` | Thu hồi token và đóng kết nối |

Thông số theo thiết bị: **quạt** `tmax tp1` (bật khi T > Tmax, tắt khi T ≤ Tp1) · **đèn sưởi** `tmin tp2` (bật khi T < Tmin, tắt khi T ≥ Tp2) · **phun sương** `hmin hp rate` (bật khi H < Hmin, tắt khi H ≥ Hp, tốc độ Vh lít/giờ) · **máy ăn** `amount` (W kg/lần) `times=HH:MM,...` · **máy uống** `volume` (Vw lít/lần) `times` · quạt/đèn/phun: `mode=auto|manual`. Cảm biến và máy đếm trứng chỉ đọc.

## 4. Đối chiếu tiêu chí

| Tiêu chí | Hiện thực | Kiểm thử |
|---|---|---|
| Xử lý truyền dòng | `linebuf.c`; client và server đều dùng | `linebuf_*`, `stream_fragmented_request`, `stream_many_requests_in_one_segment`, `stream_overlong_line_is_rejected` |
| Vào/ra socket trên server | `simnet.c` (epoll, non-blocking, EPOLLOUT, giới hạn) | `large_response_flushes_via_epollout`, `slow_reader_is_dropped`, `max_connections_enforced`, `file_descriptor_exhaustion_is_survivable` |
| Xác thực truy cập | `auth.c` (token gắn ID ứng dụng, khóa brute-force) | `auth_*`, `connect_lockout_and_busy`, `token_survives_reconnect_but_not_new_login` |
| Khởi tạo thông số thiết bị | Giá trị mặc định + `--set loại.tham_số=giá_trị`, `--temp`, `--hens`... | `sim_set_initial_parameters`, `args_all_options` |
| Quét thiết bị | UDP `SCAN` → `DEVICE`, loại trùng, bỏ qua thông điệp lạ | `scan_*`, `udp_ignores_malformed_requests`, `ctl_scan_add_remove` |
| Kết nối thiết bị | `connect` (hỏi mật khẩu), tự mở lại TCP với token cũ | `ctl_connect_*`, `ctl_reconnects_tcp_with_same_token` |
| Đổi mật khẩu | `passwd`, thu hồi phiên khác | `change_password`, `ctl_change_password_and_revocation` |
| Điều khiển bật/tắt | `on` / `off` | `on_off_switches_climate_to_manual` |
| Thiết lập thông số 4 bộ phận | `set` (kiểm tra miền giá trị + ràng buộc `tp1<tmax`...) | `set_fan_heater_mister`, `set_feeder_waterer`, `set_mode_and_atomicity` |
| Điều khiển trực tiếp + lịch | `feed`, `water`, `on/off` song song với `times=` và `mode=auto` | `direct_feed`, `direct_water`, `feeder_follows_schedule`, `manual_mode_ignores_thresholds` |
| Lấy thông tin mọi loại thiết bị | `get`, `status` | `get_info_each_type`, `ctl_connect_and_control_every_device_type` |
| Ghi log hoạt động | Vòng đệm 256 dòng + tệp `--logdir`, lệnh `log` | `log_command`, `devlog_*` |
| Quản lý chuồng nuôi | `farm add/set/show/del/use/list`, lưu tệp, ID ứng dụng cố định | `ctl_farm_management_and_persistence`, `farm_*` |

## 5. Unit test và độ phủ

```bash
make test        # 118 test (unit + tích hợp qua socket loopback thật, ~8 giây)
make coverage    # gcov, báo cáo theo tệp, thoát lỗi nếu < 90% dòng
make asan        # chạy toàn bộ test dưới AddressSanitizer + UBSan
```

Kết quả (`make coverage`): **98,4% dòng** (1.658 dòng thư viện), 90,1% nhánh; mọi tệp ≥ 94%. `make asan`: 118/118 đạt, không lỗi bộ nhớ, không rò rỉ.

Khung test tự viết (`tests/tinytest.h`), các test tích hợp chạy simulator thật trong một luồng (`tests/testsrv.h`) trên cổng tạm, nên không xung đột cổng và không cần mạng ngoài. Có cả "thiết bị giả" theo kịch bản để kiểm tra phía controller với phản hồi sai/timeout/đóng đột ngột. Việc chạy ASan đã phát hiện và giúp sửa một lỗi thật: so sánh token do client gửi với độ dài cố định có thể đọc quá vùng nhớ khi token ngắn.

Phạm vi đo: các tệp thư viện trong `src/`; **không tính** hai tệp `sim_main.c` và `ctl_main.c` (vài chục dòng đọc tham số/vòng lặp nhập và nhập mật khẩu bằng `termios`, được kiểm tra bằng `tools/demo.sh`, không bằng unit test).

## 6. Test chịu tải

```bash
make loadtest              # = bash tools/run_loadtest.sh   (DUR=8 giây/mức, MAXCONNS=2000)
build/loadtest --help      # tự chọn kịch bản: sustained | storm | scan
```

`tools/loadtest.c` là bộ sinh tải epoll đa luồng (không chặn), đo độ trễ từng yêu cầu (p50/p95/p99/max), kiểm tra tính đúng của từng phản hồi, và trả mã thoát ≠ 0 nếu vượt ngưỡng (mặc định lỗi ≤ 0,1%, p99 ≤ 200 ms). Kịch bản: tăng dần 100 → 500 → 1000 → 2000 kết nối đồng thời (mỗi kết nối xác thực rồi gửi hỗn hợp GET/PING/ON-OFF/SET liên tục), pipeline 16 yêu cầu/kết nối, bão 20.000 chu kỳ mở-xác thực-đóng, flood UDP 5.000 lệnh quét/giây, rồi kiểm tra sau tải (fd, bộ nhớ, máy chủ còn phục vụ).

Kết quả đo trên môi trường kiểm thử (**1 nhân CPU dùng chung cho cả máy chủ lẫn bộ sinh tải**, loopback; chi tiết ở `docs/loadtest-report.txt`):

| Kịch bản | Kết nối | Thông lượng | p50 | p99 | Lỗi |
|---|---:|---:|---:|---:|---:|
| sustained | 100 | 172.115 req/s | 0,54 ms | 1,47 ms | 0 |
| sustained | 500 | 126.714 req/s | 3,8 ms | 7,2 ms | 0 |
| sustained | 1.000 | 120.964 req/s | 7,8 ms | 13,1 ms | 0 |
| sustained | 2.000 | 111.415 req/s | 17,2 ms | 28,3 ms | 0 |
| pipeline 16 | 500 | 282.131 req/s | 26,7 ms | 42,2 ms | 0 |
| storm | 200 đồng thời | 33.041 kết nối/s | 1,9 ms | 4,9 ms | 0 |
| scan flood | – | 5.000 SCAN/s | – | – | phản hồi 100% (400.000/400.000) |

Tổng ≈ 7,8 triệu yêu cầu, 24.346 kết nối, 0 lỗi, 0 kết nối bị ngắt bất thường. Sau tải: số fd của máy chủ về đúng mức ban đầu (40) và RSS chỉ 7,9 MB, tức không rò rỉ. Độ trễ tăng gần tuyến tính theo số kết nối vì máy chủ chạy một luồng và máy test chỉ có một nhân.

## 7. Giới hạn và lưu ý

- Chỉ Linux (epoll, timerfd, eventfd, `getrandom`).
- Mật khẩu và token đi trên TCP **không mã hóa** (đúng phạm vi bài tập); không dùng ngoài mạng tin cậy.
- Lệnh quét mặc định broadcast `255.255.255.255`; một số mạng/máy ảo chặn broadcast, khi đó dùng `--scan-ip <địa chỉ máy chạy simulator>`.
- Simulator là một luồng epoll duy nhất, đủ cho hàng nghìn kết nối như đã đo; muốn mở rộng nhiều nhân cần chia thiết bị ra nhiều tiến trình (mỗi tiến trình một chuồng, `--scan-port` dùng chung nhờ `SO_REUSEPORT`).
- Thời gian mô phỏng tua nhanh bằng `--speed`; lịch ăn/uống chạy theo đồng hồ mô phỏng.
