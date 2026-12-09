# Các bước thực hiện chương trình

- Bật WSL
- Kết nối SSH vào Kobo thông qua KOReader: ssh -p 2222 root@[IPv4]
- Nhập mật khẩu: 0653
- Build chương trình:
  - Build C: ***arm-linux-musleabihf-gcc -static [path/to/file_name].c   -I/mnt/d/CodeFiles/KoboPlugins/   [path/to/library/libfbink.a   -lm -lpthread   -o [path/to/dest/executable_file***
    - Ví dụ: arm-linux-musleabihf-gcc -static hello_popup.c   -I/mnt/d/CodeFiles/KoboPlugins/   /mnt/d/CodeFiles/KoboPlugins/FBInk/Release/libfbink.a   -lm -lpthread   -o hello_popup
  - Chép vào Kobo bằng ssh: scp -P 2222 [source_path] root@[IPv4]:[dest_path]
    - Ví dụ: **scp -P 2222 [./hello_popup] root@[192.168.1.161]:[/mnt/onboard/.adds/google-translate/hello_popup]**
  - Build C++: **arm-linux-musleabihf-g++ -std=c++17 -O2 -static popup_scroll.cpp   -I/mnt/d/CodeFiles/KoboPlugins/FBInk   /mnt/d/CodeFiles/KoboPlugins/FBInk/Release/libfbink.a   -lm -lpthread   -o popup_scroll**
- Copy file executable sang Kobo banwfg ssh: scp -P 2222 ./hello_popup root@192.168.1.161:/mnt/onboard/.adds/google-translate/hello_popup
scp -P 2222 ./hello_popup root@172.20.10.3:/mnt/onboard/.adds/google-translate/hello_popup