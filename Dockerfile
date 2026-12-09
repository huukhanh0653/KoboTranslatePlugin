# syntax=docker/dockerfile:1
FROM --platform=$BUILDPLATFORM debian:bookworm-slim AS toolchain
RUN dpkg --add-architecture armhf \
    && sed 's/^Types: deb$/Types: deb-src/' /etc/apt/sources.list.d/debian.sources \
        > /etc/apt/sources.list.d/debian-source.sources \
    && apt-get update \
    && apt-get install -y --no-install-recommends ca-certificates dpkg-dev fonts-dejavu-core git \
        make pkg-config gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf qemu-user \
        libfreetype-dev:armhf libi2c-dev:armhf libjson-c-dev:armhf libsqlite3-dev:armhf \
        libssl-dev:armhf zlib1g-dev:armhf
ENV PKG_CONFIG_LIBDIR=/usr/lib/arm-linux-gnueabihf/pkgconfig:/usr/share/pkgconfig

FROM toolchain AS libraries
ARG FBINK_REVISION=bab62e96716ef978dab52048eb4d1c79a8eecfa7
RUN git clone https://github.com/NiLuJe/FBInk.git /opt/FBInk \
    && git -C /opt/FBInk checkout "$FBINK_REVISION" \
    && git -C /opt/FBInk submodule update --init --depth 1 stb \
    && install -D /usr/include/i2c/smbus.h /opt/FBInk/libi2c-staged/include/i2c/smbus.h \
    && install -D /usr/lib/arm-linux-gnueabihf/libi2c.a /opt/FBInk/libi2c-staged/lib/libi2c.a \
    && touch /opt/FBInk/libi2c.built \
    && make -C /opt/FBInk -j2 staticlib KOBO=1 MINIMAL=1 IMAGE=1 CROSS_TC=arm-linux-gnueabihf \
        CFLAGS="-O2 -flto=2" LDFLAGS="-Wl,--as-needed"
WORKDIR /opt/curl
# Build HTTPS-only libcurl from Debian's patched curl source for static deployment.
RUN apt-get source curl \
    && cd curl-*/ \
    && ./configure --host=arm-linux-gnueabihf --disable-shared --enable-static --disable-docs \
        --with-openssl --with-zlib --without-brotli --without-zstd --without-nghttp2 \
        --without-libidn2 --without-libpsl --without-libssh2 --without-librtmp \
        --disable-ldap --disable-ldaps --disable-ftp --disable-tftp --disable-file \
        --disable-dict --disable-gopher --disable-imap --disable-mqtt --disable-pop3 \
        --disable-rtsp --disable-smb --disable-smtp --disable-telnet \
    && make -j2 -C lib \
    && install -D lib/.libs/libcurl.a /opt/kobo-curl/lib/libcurl.a \
    && cp -r include /opt/kobo-curl/

FROM libraries AS build
WORKDIR /workspace
COPY Makefile main.cpp ./
COPY src/ src/
COPY tests/ tests/
COPY deploy/ deploy/
RUN make -j2 CXX=arm-linux-gnueabihf-g++ FBINK_DIR=/opt/FBInk CURL_DIR=/opt/kobo-curl STATIC=1 build test-build \
    && qemu-arm ./build/tests ./deploy/config.json /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf \
    && qemu-arm ./build/kobo-translate --help \
    && install -Ds --strip-program=arm-linux-gnueabihf-strip ./build/kobo-translate /output/kobo-translate/kobo-translate \
    && install -m 755 deploy/run /output/kobo-translate/run \
    && install -m 644 deploy/config.json /output/kobo-translate/config.json \
    && install -m 644 /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf /output/kobo-translate/DejaVuSans.ttf \
    && install -m 644 /usr/share/doc/fonts-dejavu-core/copyright /output/kobo-translate/DejaVu-LICENSE \
    && install -m 644 /etc/ssl/certs/ca-certificates.crt /output/kobo-translate/ca-certificates.crt \
    && install -m 644 deploy/nickelmenu /output/nickelmenu

FROM scratch AS package
COPY --from=build /output/ /
