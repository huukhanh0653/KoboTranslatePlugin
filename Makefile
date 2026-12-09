CXX ?= c++
PKG_CONFIG ?= pkg-config
FBINK_DIR ?= FBInk
FBINK_LIBRARY ?= $(FBINK_DIR)/Release/libfbink.a

CPPFLAGS += -Isrc -isystem $(FBINK_DIR) $(subst -I,-isystem ,$(shell $(PKG_CONFIG) --cflags freetype2 json-c sqlite3))
CXXFLAGS += -std=c++17 -O2 -Wall -Wextra -Wpedantic -pthread -MMD -MP

ifeq ($(STATIC),1)
    CURL_DIR ?= /opt/kobo-curl
    CPPFLAGS += -isystem $(CURL_DIR)/include
    LDFLAGS += -static
    CURL_LIBS = $(CURL_DIR)/lib/libcurl.a -lssl -lcrypto -lz
    PACKAGE_LIBS = $(shell $(PKG_CONFIG) --static --libs freetype2 json-c sqlite3)
else
    CPPFLAGS += $(shell $(PKG_CONFIG) --cflags libcurl)
    CURL_LIBS = $(shell $(PKG_CONFIG) --libs libcurl)
    PACKAGE_LIBS = $(shell $(PKG_CONFIG) --libs freetype2 json-c sqlite3)
endif

LDLIBS += $(CURL_LIBS) $(PACKAGE_LIBS) -lm -pthread
SHARED_OBJECTS = build/settings.o build/translation.o build/popup.o

.PHONY: build test-build test package
build: build/kobo-translate
test-build: build/tests
test: test-build
	./build/tests ./deploy/config.json "$(FONT)"

package:
	docker build --output type=local,dest=dist .

build/kobo-translate: build/main.o build/device.o $(SHARED_OBJECTS) $(FBINK_LIBRARY)
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

build/tests: build/test.o $(SHARED_OBJECTS)
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@

build/main.o: main.cpp
	@mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/test.o: tests/test.cpp
	@mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/%.o: src/%.cpp
	@mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

-include $(wildcard build/*.d)
