# Các bước thực hiện chương trình

- Bật WSL
- Kết nối SSH vào Kobo thông qua KOReader: ssh -p 2222 root@[IPv4]
- Nhập mật khẩu: 0653
- Build chương trình:

    Trước tiên, chạy lệnh: export PATH="$HOME/toolchains/arm-linux-musleabihf-cross/bin:$PATH"

  - Build C: ***arm-linux-musleabihf-gcc -static [path/to/file_name].c   -I/mnt/d/CodeFiles/KoboPlugins/   [path/to/library/libfbink.a   -lm -lpthread   -o [path/to/dest/executable_file***
    - Ví dụ: arm-linux-musleabihf-gcc -static hello_popup.c   -I/mnt/d/CodeFiles/KoboPlugins/   /mnt/d/CodeFiles/KoboPlugins/FBInk/Release/libfbink.a   -lm -lpthread   -o hello_popup

  - Chép vào Kobo bằng ssh: scp -P 2222 [source_path] root@[IPv4]:[dest_path]
    - Ví dụ: **scp -P 2222 [./hello_popup] root@[192.168.1.161]:[/mnt/onboard/.adds/google-translate/hello_popup]**

  - Build C++ pop-up (implementation modules are in `TranslatePlugin/`). Translation runs the Kobo's `wget` command, so no libcurl headers or libraries are needed at build time:
    `arm-linux-musleabihf-g++ -std=c++17 -O2 -static main.cpp -I/mnt/d/CodeFiles/KoboPlugins/FBInk /mnt/d/CodeFiles/KoboPlugins/FBInk/Release/libfbink.a -lm -lpthread -o popup_scroll`
- The Kobo must have the `wget` executable on `PATH`, built with HTTPS/TLS support and access to a valid CA certificate bundle.
- Translation uses Google's unofficial, unauthenticated `translate.googleapis.com` endpoint (not Google Cloud Translate); the Kobo needs network access. Run `./popup_scroll <source> <target> "<message>" [font-file]`, for example `./popup_scroll en vi "Hello world" "NotoSans-Regular.ttf"`. Use Google Translate language codes; omitted language/message arguments default to `auto`, `vi`, and `Hello World`. Language selection is provided through these arguments; the popup contains no language selectors.
- An optional fourth argument selects a TTF/OTF filename under `/mnt/onboard/fonts` (searched recursively), for example to choose a language-specific font per Nickel Menu item. If omitted, the app uses the Kobo `readingFontFamily`; if either font is unavailable, it falls back to UTF-8 Unifont.
- Popup starts one `-` step below the reader's `readingFontSize` (or a DPI-based fallback). The `+`/`-` controls adjust it; fallback fonts use FBInk's supported font multipliers.
- Closing the popup restores its saved framebuffer region and refreshes it before exit.
- Copy file executable sang Kobo banwfg ssh: scp -P 2222 ./hello_popup root@192.168.1.161:/mnt/onboard/.adds/google-translate/hello_popup
  scp -P 2222 ./hello_popup root@172.20.10.3:/mnt/onboard/.adds/google-translate/hello_popup
