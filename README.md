# Kobo Translate cho Nickel

Bôi đen một đoạn văn trong trình đọc mặc định của Kobo Libra Colour và chọn **Dịch văn bản**. NickelMenu chuyển đoạn đã chọn cho chương trình C++. Popup dùng FBInk để hiển thị nguyên văn và bản dịch trên màn hình E Ink. **Close** trả lại trang sách. Vuốt trong vùng chữ, chạm thanh cuộn hoặc kéo con trượt khi nội dung vượt chiều cao popup.

## Build và cài đặt

Cần Docker và phiên bản [NickelMenu](https://pgaskin.net/NickelMenu/) hỗ trợ menu `selection` trên firmware đang chạy.

```sh
make package
```

Docker build chương trình ARMv7 hard-float, chạy các kiểm tra bằng QEMU và xuất gói vào `dist/`. Gói kèm font DejaVu Sans dự phòng và bộ CA cho HTTPS.

1. Chép thư mục `dist/kobo-translate` vào `.adds/` trên bộ nhớ Kobo. Nếu đã cài bản trước, giữ bản `config.json` đang dùng và áp dụng các trường mới từ file mẫu.
2. Chép `dist/nickelmenu` thành `.adds/nm/kobo-translate`. NickelMenu sẽ thêm mục **Dịch văn bản** vào menu chọn đoạn.
3. Bật Cloud Translation Basic trên dự án Google Cloud có billing và tạo API key giới hạn cho Cloud Translation API. Đặt quota ở mục **Dùng trong hạn mức miễn phí** trước khi dịch trên Kobo. [Thiết lập Cloud Translation](https://docs.cloud.google.com/translate/docs/setup)
4. Cấu hình launcher để biến môi trường `KOBO_TRANSLATE_GOOGLE_API_KEY` có giá trị khi NickelMenu chạy. Launcher đi kèm có thể đọc key từ `/etc/kobo-translate.key` trên phân vùng hệ thống thông qua phiên shell quản trị sẵn có. Đặt quyền `0600` và lưu đúng một dòng. Để nhập key mà không đưa nó vào lịch sử lệnh, chạy khối sau trong shell trên Kobo, dán key rồi nhấn Enter.

   ```sh
   (
     umask 077
     trap 'stty echo' EXIT
     stty -echo
     IFS= read -r key
     printf '%s\n' "$key" > /etc/kobo-translate.key
     chmod 600 /etc/kobo-translate.key
   )
   ```

5. Bật Wi-Fi, mở một EPUB/KEPUB trong Nickel, bôi đen đoạn văn và chọn **Dịch văn bản**. Thử một câu ngắn, một đoạn có dấu tiếng Việt và một đoạn đủ dài để hiện thanh cuộn. Nếu launcher không mở popup, xem `.adds/kobo-translate/error.log` từ bộ nhớ Kobo.

Chương trình gửi đoạn đang chọn đến Google qua HTTPS. Mã nguồn và file cấu hình mẫu không chứa API key. Để ngừng dùng bản dịch, di chuyển mục NickelMenu ra khỏi `.adds/nm/`, sau đó có thể gỡ thư mục chương trình và file key.

## Dùng trong hạn mức miễn phí

Google áp dụng khoản tín dụng hằng tháng tương đương 500.000 ký tự dịch NMT. Trên dự án dành cho Kobo, mở quota của Cloud Translation API trong Google Cloud Console và đặt **Characters sent to general model per project per day** ở mức **15.000** hoặc giữ mức thấp hơn nếu dự án đã đặt. Với tháng 31 ngày, mức này tương đương tối đa 465.000 ký tự từ dự án đó. Khi có dịch vụ Cloud Translation khác dùng chung khoản tín dụng, tính cả phần sử dụng đó. [Bảng giá Google Cloud](https://cloud.google.com/translate/pricing) · [Mở quota của Cloud Translation API](https://console.cloud.google.com/apis/api/translate.googleapis.com/quotas)

Quota được áp dụng ở Google Cloud và có thể mất đến 24 giờ để có hiệu lực. Khi chạm giới hạn theo ngày, popup báo đã hết quota và vẫn cho đóng bằng **Close**. Quota ngày đặt lại lúc nửa đêm theo giờ Pacific. [Hạn mức Cloud Translation](https://docs.cloud.google.com/translate/quotas)

## Cấu hình thiết bị

Chỉnh `.adds/kobo-translate/config.json` trên máy. Mẫu trong repo là [deploy/config.json](deploy/config.json).

| Khóa | Tác dụng |
| --- | --- |
| `google.source_language`, `target_language` | Mặc định nhận diện ngôn ngữ gốc và dịch sang tiếng Việt. Dùng mã ISO do Google hỗ trợ. |
| `google.certificate_file`, `timeout_seconds`, `maximum_input_bytes` | Bộ CA, thời gian chờ mạng và giới hạn kích thước đoạn gốc. Timeout chỉ áp dụng cho yêu cầu Google. Popup vẫn mở khi có lỗi. |
| `reader.preferences_file`, `database_file` | Đường dẫn tùy chọn Nickel và cơ sở dữ liệu. Đặt đường dẫn DB thành chuỗi rỗng để chỉ lấy cấu hình toàn cục. |
| `reader.font_directories`, `fallback_font_file` | Thư mục dò font TTF/OTF/TTC theo tên family và font dự phòng khi không tìm thấy font hoặc ký tự. Có thể thêm thư mục chứa font chép vào Kobo. |
| `reader.nickel_size_multiplier`, `fallback_font_pixels`, `minimum_font_pixels`, `maximum_font_pixels` | Hệ số chuyển kích thước Nickel sang pixel, cỡ chữ dự phòng và giới hạn cỡ chữ của popup. |
| `popup` | Giới hạn kích thước theo phần trăm màn hình và các khoảng cách ở DPI tham chiếu. Mọi vùng vẽ và vùng chạm trong popup dùng chung tọa độ bố cục. |
| `input.device_directory`, `touch_device`, `reader_keys` | Nơi dò evdev, đường dẫn touchscreen ghi đè và mã phím mà trình đọc dùng, gồm 193/194 trên Libra Colour. |

NickelMenu chỉ truyền văn bản. Chương trình lấy font và cỡ chữ đã lưu cho sách có `DateLastRead` gần nhất, rồi dùng mục `[Reading]` trong `Kobo eReader.conf` nếu không có thiết lập riêng. Khi Nickel chưa ghi thay đổi mới hoặc khi sách áp font bằng CSS riêng, popup có thể khác trang đang đọc. FreeType hỗ trợ glyph tùy theo font đã cài, với phạm vi đã kiểm tra tập trung vào chữ Latin và tiếng Việt. Chương trình chưa định hình chữ phức hợp hoặc đảo chiều dòng cho ngôn ngữ RTL.

Popup giữ độc quyền các thiết bị chạm, bút và phím lật trang đã nhận diện qua evdev. Thao tác ngoài popup bị bỏ qua. `Close` khôi phục vùng framebuffer đã lưu rồi nhả input. FBInk cần truy cập được framebuffer dùng chung với Nickel. Các máy có framebuffer riêng theo tiến trình như một số Kobo dùng Sunxi cần cách tích hợp hiển thị khác. Việc đổi hướng, tự ngủ và phục hồi từ Nickel cần kiểm tra trên firmware đích.

## Mã nguồn và kiểm tra

- `main.cpp` điều phối một popup tại một thời điểm và chạy dịch trên luồng nền.
- `src/settings.*` đọc cấu hình và tùy chọn Nickel. SQLite mở ở chế độ chỉ đọc.
- `src/translation.*` gửi JSON với `format=text` đến Google Cloud Translation Basic và giải mã phản hồi UTF-8 bằng json-c.
- `src/popup.*` tải font bằng FreeType, đo và ngắt dòng UTF-8, tính bố cục, vẽ bitmap và xử lý điều khiển popup.
- `src/device.*` chuẩn hóa tọa độ chạm, giữ input và vẽ/khôi phục framebuffer qua FBInk.

Để chạy kiểm tra trên Mac hoặc Linux với trình biên dịch C++17, pkg-config, FreeType, json-c, SQLite và libcurl đã có sẵn:

```sh
make test FONT=/duong/dan/toi/font-co-tieng-Viet.ttf
```

`make package` kiểm tra bản ARM tương ứng mà không cần cắm Kobo. Việc thử bôi đen trong Nickel, dịch bằng key thật, cuộn, khóa phím lật trang và khôi phục trang cần thiết bị thật.
