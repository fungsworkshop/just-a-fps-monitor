HOST_CXX    ?= g++
MINGW_CXX   ?= x86_64-w64-mingw32-g++
WINDRES     ?= x86_64-w64-mingw32-windres

BUILD_DIR   := build
DIST_EXE    := dist/just-a-fps-monitor.exe
TEST_BIN    := $(BUILD_DIR)/unit_tests

WIN_SRCS := \
	src/main.cpp \
	src/config.cpp \
	src/metrics.cpp \
	src/win_util.cpp \
	src/hwinfo_shm.cpp \
	src/fps_monitor.cpp \
	src/sys_monitor.cpp \
	src/gpu_monitor.cpp \
	src/ui/overlay.cpp \
	src/ui/tray.cpp \
	src/ui/options.cpp \
	src/ui/app.cpp

WIN_CXXFLAGS := -std=c++20 -Os -Wall -Wextra -Werror \
	-DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 \
	-ffunction-sections -fdata-sections

WIN_LDFLAGS := -municode -mwindows -s -Wl,--gc-sections \
	-static -static-libgcc -static-libstdc++

WIN_LIBS := -luser32 -lgdi32 -lshell32 -lcomctl32 -ladvapi32 -lole32 -loleaut32 -lpdh -ldwmapi

.PHONY: all test windows clean

all: test windows

test: $(BUILD_DIR)
	$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror \
		tests/unit_tests.cpp src/config.cpp src/metrics.cpp src/fps_monitor.cpp \
		-o $(TEST_BIN)
	./$(TEST_BIN)

windows: $(BUILD_DIR) dist
	$(WINDRES) -I resources -I src -i resources/app.rc -o $(BUILD_DIR)/app_rc.o -O coff
	$(MINGW_CXX) $(WIN_CXXFLAGS) $(WIN_SRCS) $(BUILD_DIR)/app_rc.o $(WIN_LDFLAGS) $(WIN_LIBS) -o $(DIST_EXE)
	ls -lh $(DIST_EXE)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

dist:
	mkdir -p dist

clean:
	rm -rf $(BUILD_DIR)
