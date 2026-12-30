# Megler trên WP8.1: bàn giao

## CHUYỂN SANG MÁY KHÁC
1. `git clone -b wp81 https://github.com/namvunhatle/megler-w10m ~/Work/megler-w10m`
2. Clone `wp8-xap-linux` vào `~/Work/wp8-xap-linux`, chạy `./setup.sh` (công cụ cài .xap qua cáp).
3. Đăng nhập `gh`, rồi chạy `~/Work/megler-w10m/tools/wp81/run/dung_lai.sh`: tải gói W10M 1035 (kiểm SHA-256), ANGLE 2.1.9, lấy framework Android và vá lại ART, vào `~/Work/mi4win10/port81/tmp_megler`.
4. Chép tay `msvcp120_app.dll`, `msvcr120_app.dll` từ máy cũ vào `angle_nuget/vclibs/` ở thư mục đó (lấy từ ROM nên không đưa lên đây).
5. Cắm Mi 4, trong thư mục đó chạy `bash build_roi_chay.sh -`.

Tên file `.sh`, `.py` nhắc bên dưới nằm ở `tools/wp81/run/`. `core_<số>/`, `screen_<số>/`, `ui_<số>/` là bản build ở máy cũ, tải lại từ GitHub Actions khi còn. Gói Google: `python3 -I ../gapps.py` chạy trong `w10m_1035/` (tạo `gapps/` trước).

## LÀM TIẾP: HTTPS → GMS / Google Play (người dùng yêu cầu 2026-12-30 cuối ngày)

Người dùng: "muốn mang gms và google play service". Dừng lại theo yêu cầu, chưa viết mã gì cho phần này.

**Đã đo trên Mi 4 (`demo/network.apk`):** tra tên miền được, nối TCP tới www.google.com:443 được; rồi VĂNG ở `libcrypto.so+0x99f10`, lệnh ARM `00c09fe5 0ff08ce0` (ldr ip,[pc]; add pc,ip,pc: miếng nối Thumb→ARM của trình liên kết), lúc bắt tay TLS.

**Mã ARM còn lại (quét blx, `quet.py` cạnh file này; dịch ngược: `da.py`, cần capstone, chỉ là ước lượng, có báo nhầm):** 7 hàm trong libcrypto của framework; libunwind (ngoại lệ C++) trong hầu hết thư viện; và trong thư viện của Google: libconscrypt_gmscore_jni, libcronet (Phonesky), libukey2, libjingle... Vá tay từng file không đủ: cần **bộ dịch ARM→Thumb-2 lúc nạp thư viện** trong lõi (thiết kế có sẵn: `docs/ARM-TO-THUMB.md`). Nó cũng giúp app/game thường có mã ARM.

**Thứ tự đề xuất:**
1. Bộ dịch ARM→Thumb (hoặc tạm: dựng lại BoringSSL không asm để có HTTPS trước). Kiểm bằng `network.apk`.
2. Đo giới hạn RAM thật của app (chưa biết; mới biết còn ~1,48 GB địa chỉ). GmsCore chạy NGAY TRONG tiến trình của từng app, nên đây là rủi ro lớn nhất.
3. Bàn phím (IInputPane2 đã có trong MiniXaml) để đăng nhập.
4. Nối `megler_run_config.gms_apk_path`, `gsf_apk_path` (xem app/Megler/player/Session.cpp ~486-542), thử microG hoặc GmsCore, rồi Phonesky.
- Trong MỘT lần mở Megler chỉ chạy một app; cài APK thành app riêng (bước 4 cũ) chưa làm.

**Gói Google** (từ W10M 1035, KHÔNG đưa lên GitHub): `w10m_1035/gapps/` — PrebuiltGmsCore 249 MB (dex 108 MB), Phonesky 106 MB (dex 58 MB), GoogleServicesFramework 4 MB, MicroGGmsCore 103 MB (dex 46 MB). GmsCore này chỉ có armeabi-v7a.

**Chưa có:** âm thanh, bàn phím, hiện hình thẳng từ GPU (`GfxHost::setWindow`), biểu tượng APK thật chưa kiểm.
**Trên máy:** app "Megler" (…8111) là bản thư viện core_52791305605. Downloads có `demos.apk`, `megler-demo.apk` do mình chép vào.

## CHẶNG 4 (ghép lõi + đồ họa + framework Android) — 2026-12-30 đêm

**Thứ tự đã thống nhất:** (1) app Android nhỏ có hình → (2) nạp framework, mở app Java đơn giản → (3) chọn APK trên máy và chạy → (4) cài APK thành app riêng → (5) Google Play Services / Play. UI tự vẽ (MiniXaml) tạm gác.

**Bước 1 XONG:** `megler-demo.apk` chạy 60 hình/giây trên Mi 4 (GLES 2.0, Direct3D 9_3).

**Bước 2: `hello.apk` (Java) ĐÃ LÊN KHUNG HÌNH ĐẦU** trên Mi 4 (bản build core_52787769107, commit d3588a78): khung đầu sau 711 ms, Direct2D vẽ bằng GPU, SQLite chạy, còn trống 1474 MB địa chỉ. NGƯỜI DÙNG XÁC NHẬN: thấy chữ, nút, bấm Press chữ đổi. **BƯỚC 2 XONG.** **BƯỚC 3:** thư viện ĐÃ LÊN trên Mi 4 (core_52791305605, commit 9eaeeb56): `app/Wp81Core/Library.cpp` liệt kê APK trong C:\Data\Users\Public\Downloads (quyền ID_CAP_PUBLIC_FOLDER_FULL, đọc được), chạm là chạy, một app mỗi lần mở Megler. Người dùng báo mở Megler OK (chưa nói rõ đã chạm chạy APK thật nào). Mở thư viện: `build_roi_chay.sh -` hoặc `JAVA=1 chay_app.py <core_dir> -`. Chép APK qua cáp: gio copy vào mtp://…/Phone/Downloads. Tiếp: hiện hình thẳng từ GPU (GfxHost::setWindow) thay vì qua bộ nhớ, rồi bước 3.

Chi tiết bước 2:
- Framework lấy từ gói W10M **1035** (khớp lõi của nhánh `wp81`; gói 1046 KHÔNG khớp): `w10m_1035/ra/`. Không đưa lên GitHub.
- ART chạy được sau khi bỏ mã ARM: `tools/wp81/art-thumb.{S,py}` trong repo (đổi 5 hàm sang Thumb, luôn dùng bộ thông dịch C++ thay cho mterp). Bản đã vá: `w10m_1035/va/android/lib-art/libart.so`; `chay_app.py` tự lấy file trong `va/` thay file gốc. Dịch lại .S: `ziglang cc -target thumb-freestanding-eabi -mcpu=cortex_a9 -c`.
- `hello.apk` chạy tới `onCreate`, dừng vì Direct2D WP8.1 không có bộ vẽ phần mềm (không WARP, 0x8899000B). Đã sửa `GfxHost.cpp` (`#if MEGLER_WP81`, Surface::makeAside: vẽ bằng GPU rồi đọc ngược).
- Còn mã ARM ở: libunwind trong mọi thư viện (ngoại lệ C++), 7 hàm asm + hàm chia trong `libcrypto`, hàm chia trong `libssl` (cần cho HTTPS).
- Chạy: `build_roi_chay.sh <apk> [giây]` (đợi build HEAD, tải, cài, mở, đọc log) hoặc `JAVA=1 python chay_app.py <core_dir> <apk> [giây]`. Ảnh màn hình app Java: `core_*/picture.png`.

## CHẶNG 3 (giao diện tự vẽ), 2026-12-30 tối - ĐỌC TRƯỚC
Người dùng chọn hướng 2: giữ nguyên UI W10M, KHÔNG dùng XAML của Windows, tự vẽ bằng Direct2D/DirectWrite. Không sửa lỗi vốn có của Megler.
- `app/Wp81Xaml/MiniXaml.h/.cpp`: lớp thay thế, cùng tên/namespace với Windows.UI.Xaml (measure/arrange, Grid/Stack/Border/Button/TextBlock/ScrollViewer/ListView/TextBox/Progress*/PathIcon..., chạm, cuộn, bàn phím). Màn hình cần thuộc tính nào chưa có thì thêm vào đây.
- `app/Wp81Ui/`: app mẫu "Megler UI" (ProductID ...8123), `pch.h` thay pch của Megler; dịch NGUYÊN BẢN `ui/Theme.cpp`, `shell/Text.cpp`, `shell/Strings.cpp`. Khung 4 tab chép từ AppShell. Workflow "WP8.1 interface".
- ĐÃ CHẠY trên Mi 4: 720x1280 (ResolutionScale 1.5, bố cục rộng 360), D3D 9_3, tiếng Việt, Roboto. Trang trong app là trang MẪU, nút chưa làm gì thật.
- Công cụ: `lay_ui.sh` (chờ build, tải về ui_<id>), `giao_dien.py <ui_id> auto|tay [giây]` (cài, mở, lấy log + ảnh shot0..3.bmp), `anh.py <ui_id>` (ghép ảnh tat_ca.png).
- Bẫy: FontWeights nằm trong Windows.UI.Xaml.dll (sai luồng) -> MxFontWeights; DisplayInformation bị từ chối trong XAP native -> DisplayProperties.
- Chưa kiểm: bàn phím (InputPane.TryShow), nút Back, cuộn bằng tay thật. Chưa có biểu tượng Segoe MDL2 (ROM không có font), chưa có DroidSansMono trong gói.
- KẾ TIẾP: đưa AppShell.cpp thật vào (thay ApplicationView/StatusBar/DisplayInformation...), rồi từng màn hình: Library, Checks, Log, Settings; sau đó nối lõi + ANGLE (ES 2.0).
- Hai app cũ "Megler screen" người dùng đã xóa khỏi máy.

# Megler trên WP8.1: bàn giao (2026-12-30)

## CHẶNG 2 (màn hình), đêm 2026-12-30 -- đọc mục này trước
- Yêu cầu của người dùng: GIỮ NGUYÊN UI của Megler W10M, mục tiêu là hỗ trợ WP8.1, chưa cần sửa lỗi vốn có của Megler.
- App thử: app/Wp81Screen (nhánh wp81 @ f162ffd1, đã push), workflow "WP8.1 screen". Lấy bản build: lay_man.sh. Cài + chạy:
  `~/Work/wp8-xap-linux/.venv/bin/python man.py <screen_id> gles|xaml [giây]` (NOINSTALL=1: chỉ mở lại). ProductID ...8122.
  (...8121 kẹt cài dở vì đã thử manifest 8.1 + AppxManifest.xml: mở ra mã 0x16c8, update 0x8103010d, install 0x8973190f. Đừng lặp lại.)
- ĐỒ HỌA CHẠY: ANGLE 2.1.9 cho Windows Phone 8.1 ARM do Microsoft build (NuGet ANGLE.WindowsStore 2.1.9, ở angle_nuget/v219), kèm
  msvcp120_app/msvcr120_app lấy từ gói VCLibs trong ROM (angle_nuget/vclibs, KHÔNG đưa lên repo). Người dùng thấy tam giác quay.
  Số đo: screen_52778906358/out_gles.txt. Chưa thử với lõi Megler (mg_egl.c dùng thêm phần mở rộng của ANGLE mới).
- XAML CHƯA CHẠY trong .xap native:
  1. thiếu resources.pri -> đã làm bằng makepri /pv 6.3.0 (mrm_pri1).
  2. .xap native không có danh tính gói (GetCurrentPackageFullName = 0x3d54...) -> app tự trả lời thay trong bảng import của
     MrmCoreR.dll và Windows.UI.Xaml.dll; ResourceManager.Current chạy được.
  3. ĐANG KẸT: HWND của CoreWindow là 0x8000xxxx, MinUser.dll không nhận (lỗi 1400) nên XAML không dựng được cửa sổ. Đã giữ thay
     SetWindowLong/SetProp, XAML đi thêm một đoạn rồi tự dọn dẹp; chưa tới OnLaunched. (twinapi.appcore, xamlpalwp cũng gọi MinUser.)
- Chưa quyết: đi tiếp bằng cách nào cho UI (xem câu trả lời cuối cho người dùng).

## CHẶNG 1 (lõi), tối 2026-12-30 
- Nhánh wp81 @ 53b814b8 (đã push). app/Wp81Core: .xap native chạy cả lõi + megler_selftest, workflow "WP8.1 core"; chỉ nối với hàm DLL WP8.1 có.
  KHÔNG có giao diện: trên máy chỉ thấy màn hình loading, kết quả ở core.log. Nên cho hiện tiến độ ở bản build sau.
- Bản đang ở máy: core_52769978139/. Chạy: `~/Work/wp8-xap-linux/.venv/bin/python chay.py <thư mục build> <nhóm,nhóm|all|probe> [giây]`
  (biến SAME = số lần đọc log không đổi thì dừng, mỗi lần 3 giây; app chưa cài thì tự thử install). Cài mất ~45 giây hoặc hơn: chạy nền.
- KẾT QUẢ trên Mi 4:
  * 145 nhóm (core_rest.log): 12.818 mục, 37 trượt. app nhỏ (APK native-test) khởi động và dừng được.
  * dvm (Java, java.lang dựng sẵn, chưa có libcore Android): 7.048 mục (gồm cả nhóm chạy trước trong lượt đó), trượt 6, đều là long_to_float (làm tròn).
  * host, small_writes: hết lỗi. Lỗi small_writes từng thấy là do file sót của lượt bị ngắt, KHÔNG phải lỗi thật.
- MÃ ARM (không phải Thumb) KHÔNG chạy ổn định: probe arm-state "LOST", gần như ngay lập tức. Thư viện có mã ARM sẽ văng.
  Megler chỉ có thiết kế (docs/ARM-TO-THUMB.md), chưa có mã chuyển.
- Còn lỗi, chưa tìm nguyên nhân:
  * guest: log dừng, app có vẻ tắt đột ngột ở t_signal_in_call (tín hiệu trong system call trên stack nhỏ); chưa có mã lỗi.
  * regcomp/regexec: 17 mục regex_run trượt (mg_tests.c:8923-8960).
  * cắt file đang có view (mg_tests.c:2142-2153); nghi do FileRenameInfoEx của Win10, chưa kiểm.
  * mkdir ở fs_ownership và inotify trượt cả ở lượt chạy lại (có thể do thư mục sót: thử gỡ app rồi cài lại).
  * starved_watch (3 lượt CHECK về ưu tiên luồng), mg_dl_open("ntdll.dll"), 3 mục ICMP trong net.
  * Một lượt có host_fork bị dừng ở small_writes: đừng chạy host_fork (chỉ dành cho PC). Nguyên nhân chưa xác nhận.
- Đã sửa: section chạy mã phải qua CreateFileMappingW/MapViewOfFile thật (wp81.c; header SDK biến chúng thành FromApp); -mtp=cp15 cho thư viện thử.
- Chưa biết: giới hạn RAM. Chưa có: ANGLE cho 8.1, framework Android 9 thật, giao diện.
- Tiếp: sửa regex, cắt file, tín hiệu; cho hiện tiến độ; rồi ANGLE. (Megler lấy ANGLE từ bản build Firefox gecko-w10m, tools/build-angle.py.)

## CẬP NHẬT tối 2026-12-30: ĐÃ CÓ CÂU TRẢ LỜI (đè lên các mục "chưa chạy", "đang chờ" bên dưới)
- WP8.1 (Mi 4, bản FULL INTEROP) CHO app tạo và chạy mã trong bộ nhớ: cả 4 cách đều "OK, code ran" (42):
  VirtualAlloc RW -> VirtualProtect RX; RWX; section bộ nhớ RW+RX; section file RW+RX. Chưa thử trên máy chỉ có dev unlock.
- App thử đổi sang .xap "Modern Native" (khuôn Angry Birds, WMAppManifest.xml), nhánh wp81 commit b5d219d2, run 52761410765:
  probe_52761410765/Wp81Probe.xap. .xap tự build, không ký, cài bằng wp8-xap-linux được. Không cần .appx.
- Mở app qua cáp: CoreCon lệnh 26, thân = 16 byte GUID (LE) -> trả u32 0. Đọc probe.txt bằng receive_file %LOCL%. Chưa có trong wpdeploy.py.
- Chưa biết: giới hạn RAM của app (MemoryManager.AppMemoryUsageLimit trả E_FAIL trong app native); app Modern Native có dùng được
  Windows.UI.Xaml không; ANGLE/D3D11 trên 8.1.
- Mi 4 nay chạy WP8.1, không phải W10M như mục "Mi 4" bên dưới.
- Bước tiếp: port lõi (core/src/host/mg_host_win32.c), chạy một .so ARM nhỏ trước, rồi ANGLE, rồi giao diện.
Mục tiêu (user): chạy app Android trên Windows Phone 8.1 bằng cách port Megler. Tạm dừng để user sang dự án khác.

## Đang ở đâu
- Fork: github.com/namvunhatle/megler-w10m (GPL-3.0), clone ~/Work/megler-w10m, nhánh `wp81` đã push. Mã Megler CHƯA sửa; chỉ thêm app/Wp81Probe và .github/workflows/wp81-probe.yml.
- App thử đã build trên GitHub Actions (windows-2022, MSVC ARM32, SDK 22621), run 52597769864: probe_52597769864/Wp81Probe.appx + .cer. CHƯA chạy trên máy nào.
- PC không có MSVC; build qua Actions.

## Câu hỏi quyết định
WP8.1 có cho app tạo và chạy mã trong bộ nhớ không? Không thấy quyền codeGeneration trong 609 capability của registry; kernelbase có VirtualProtect thường, nhân có chặn hay không thì CHƯA BIẾT.
App thử làm 4 cách (RW->RX; RWX; section bộ nhớ RW+RX; section file RW+RX), hiện lên màn hình và ghi LocalState\probe.txt, kèm giới hạn RAM.

## Đã đo (phân tích tĩnh: Megler 0.1.0.1035 ARM so với ROM Lumia 930 8.10.14219 + registry WP8.1 từ Mi 4)
- Megler.exe: thiếu 3/285 hàm (VirtualAllocFromApp, VirtualProtectFromApp, LoadPackagedLibrary); 5 tên api-set không có trên 8.1.
- WinRT: 141/192 lớp có đăng ký; 51 vắng, khoảng 14 trong đó chỉ là tên kiểu/interface. Chạy lại: python3 cmp.py (trong thư mục này).
- Lớp có mặt vẫn có thể thiếu interface mới của Win10: CHƯA kiểm.
- ANGLE/Mesa: cần kernel32.dll và UCRT, WP8.1 không có -> build lại, ANGLE trước.
- Manifest phải viết lại theo schema 8.1 (mẫu: app/Wp81Probe/AppxManifest.xml, CHƯA thử cài).
- Link được bằng import lib tự tạo từ tên hàm của DLL WP8.1 (app/Wp81Probe/lib/*.def); app thử: 85/85 hàm có trên 8.1.

## Bước tiếp
1. Chạy app thử trên máy WP8.1 đã mở khóa nhà phát triển. Đang chờ user trả lời: có Lumia 8.1 không, hay dùng Mi 4?
   Nếu Mi 4: dựng lại ảnh (lệnh cuối ../NOTES.md) và tìm cách đưa app vào ảnh; flash xóa W10M nên PHẢI HỎI, và hỏi có cần sao lưu mới trước không.
2. Có cách chạy được: port lõi (core/src/host/mg_host_win32.c) -> ANGLE -> giao diện (app/Megler). Bị chặn cả 4: tìm cách mở khóa sâu hơn, không có thì dừng.

## Mi 4
Đã khôi phục W10M 15254.603 từ ../../backup/w10m_15254_full ngày 2026-12-30: đọc lại khớp từng byte, user xác nhận lên máy, giờ đã đồng bộ. Ghi 14 ph 53 s, cả quy trình khoảng 36 phút.
`flash-wp81.sh restore` không đọc lại; lần này đã chạy tay: qdl -R write -> qdl -R read -> cmp -> reset.

## File ở đây
Còn: probe_52597769864/, cmp.py, wp81_classes.txt. Đã xóa 2026-12-30 cho nhẹ ổ: megler_arm.appx (tải lại từ release v0.1.0.1035), pe/ (các file PE trong gói đó), wp81_sys/ (../extract.py ../donor/lumia930_8.10.14219.ffu wp81_sys). cmp.py cần có lại cả ba.
