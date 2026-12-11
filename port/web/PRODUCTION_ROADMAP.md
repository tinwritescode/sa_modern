# sa_modern Web Client — Production Readiness Roadmap (GTAVLC)

Tài liệu tổng hợp các hạng mục còn lại để đưa `sa_modern` Web client (đã hoàn thành Mốc 1 + Mốc 2, pass 43/43 protocol tests, Dual-Browser Chrome+WebKit E2E và `gtavlc.amx` + Rust `gtavlc-relay` E2E với 0 `pageErrors`, 0 kick) lên **production thật** cho GTAVLC.

---

## P0 — Bắt buộc trước khi mở cho người chơi thật (Blockers)

### 1. Độ tin cậy tầng mạng RakNet trên internet thật (`port/web/samp/raknet_client.cpp`)
- Bổ sung hàng đợi gửi lại (**retransmission queue**) cho các gói `RELIABLE` / `RELIABLE_ORDERED` bị mất trên kết nối 4G/Wi-Fi.
- Bổ sung hàng đợi sắp xếp thứ tự (**ordering buffer**) khi gói `RELIABLE_ORDERED` đến sai thứ tự (tránh rớt dialog, mất spawn hoặc mất object khi mạng jitter).
- Cân nhắc tái sử dụng trực tiếp lớp reliability từ `openmultiplayer/RakNet` hoặc `Knogle/RakNet` (MIT).

### 2. Bắn súng, phím tương tác thật & tiếng Việt chiều gửi (`port/web/samp/samp_game.cpp`, `port/web/shell.html`)
- **Raycast đạn thật:** Khi người chơi bóp cò bằng chuột, dùng `CWorld::ProcessLineOfSight` phát hiện va chạm với remote ped / vehicle / object để gửi đúng `BulletSync (206)` (`hitType = 1/2/3`, `hitId`, `offset`) và `GiveTakeDamage (115)`.
- **Đồng bộ phím bấm thật từ `CPad`:** Map đầy đủ `keys`, `lrKey`, `udKey` (`Y`, `N`, `F`, `H`, `C`, `Alt`, `Space`, chuột trái/phải) vào `OnFootSync (207)`, `InCarSync (200)` và `PassengerSync (211)` để kích hoạt shop, job, cốp xe, còi xe và lên/xuống xe bình thường.
- **Encode CP1258 chiều gửi đi:** Chuyển tiếng Việt có dấu sang Windows-1258 trước khi gửi chat và dialog input lên server (tái sử dụng `cp1258` từ `gtavlc/web/server/cp1258.ts`).

### 3. Tích hợp vào `gtavlc-web` (`/play`, `/game-client`) & CDN Asset
- Gắn `gta_sa.html`, `gta_sa.wasm(.br/.gz)` và `opfs_range_fs.js` vào `gtavlc/web/server/game-client.ts` (khuyến nghị đặt sau feature flag `?engine=sa_modern` để thử nghiệm song song với client cũ), tự động truyền HMAC ticket (`?relay=...&t=...&ticket=...&nick=...&dl=1`) và cấu hình CSP phù hợp.
- Upload bộ asset GTA:SA lite lên **Cloudflare R2 / CDN** hỗ trợ `Accept-Ranges: bytes`, CORS, `Cache-Control: immutable`, kèm manifest từ `port/web/pack_assets.py`.
- Thay màn hình overlay boot kỹ thuật bằng màn hình khởi động có thanh tiến độ tải rõ ràng.

---

## P1 — Trải nghiệm GTAVLC hàng ngày (RP, Mobile & ổn định phiên dài)

### 4. Mobile / Touch Controls, `mobile-hud` & Voice 3D
- Nối `gtavlc/web/public/cef/mobile-hud/` (`gtavlcHudAct`) vào `CPad` của `sa_modern`, thêm joystick cảm ứng / xoay camera, áp dụng giới hạn độ phân giải và 30 FPS trên thiết bị cảm ứng.
- Nhúng `voice-client.js` (`&proto=voice` qua Rust `gtavlc-relay`) và đồng bộ vị trí/hướng camera local để sử dụng voice chat 3D.

### 5. RPC phụ trợ RP, Độ xe & Custom Car Skin
- **RP thường dùng:** `PlaySound (16)`, `GivePlayerMoney / ResetPlayerMoney (18/20)`, `SetPlayerWantedLevel (133)`, `SendDeathMessage (55)`, `CreateExplosion (79)`, `UnoccupiedSync (209)`, `SetObjectMaterialText (84 type 2)` vẽ chữ lên `RwTexture`, `SelectTextDraw` (nếu còn màn cũ chưa qua CEF).
- **Độ xe & Custom Car Skin:** `AddVehicleComponent / Remove (57/68)`, `ChangeVehicleColor`, `ChangeVehiclePaintjob`, `SetVehicleNumberPlate (123)` và mở rộng loader 0.3.DL / custom TXD+DFF cho xe.

### 6. Soak Test Bộ nhớ WASM & Anticheat phiên dài
- Kiểm thử di chuyển liên tục toàn bản đồ LS → SF → LV trong 30–60 phút để bảo đảm không rò RAM vượt trần `MAXIMUM_MEMORY=1GB` (dọn `CObject`, custom TXD, `CStreaming` khi stream-out).
- Kiểm tra tương thích dài hạn với `gtavlc-ac.so` và `Nex-AC` trong các tình huống lái xe tốc độ cao, rơi tự do, hoặc mạng chập chờn.

---

## P2 — Hoàn thiện & Vận hành

- Ẩn khung log và HUD debug mặc định (chỉ hiện khi có `?debug=1`).
- Xử lý mượt reconnect WebSocket, chuyển tab background và unlock WebAudio trên iOS Safari.
- Tự động hóa CI build WASM (`emcmake` + `pack_assets.py` tạo `.br`/`.gz` + đẩy lên R2/CDN).
