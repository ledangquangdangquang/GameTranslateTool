# Linux build for UnityTL (CLI + core). The GUI (Dear ImGui + DirectX 11) is
# Windows-only; on Linux only the command-line tool is built.
#
#   make            # build dist/unitytl-cli
#   make tests      # build the test binaries into build/linux/tests
#   make clean
#
# Needs: g++ (C++17), zlib dev headers. On this box zlib lives under /usr, which
# the Nix toolchain does not search by default, hence the explicit -I/-L.

CXX      ?= g++
CXXSTD   := -std=c++17
OPT      := -O2
WARN     := -Wall -Wno-unused-function -Wno-sign-compare
INCLUDES := -Isrc -Ithird_party/zstd -Ithird_party/stb -I/usr/include
CXXFLAGS := $(CXXSTD) $(OPT) $(WARN) $(INCLUDES) -D_GNU_SOURCE -MMD -MP
LDFLAGS  := -L/usr/lib/x86_64-linux-gnu
LDLIBS   := -lz -lpthread

BUILD := build/linux

CORE_SRC := \
  src/bytes.cpp src/json.cpp src/lz4.cpp src/bzip2.cpp src/bundle.cpp src/serialized.cpp \
  src/typetree.cpp src/csv.cpp src/formats.cpp src/catalog.cpp src/translate.cpp src/project.cpp \
  src/downloader.cpp src/gamemaker.cpp src/godot.cpp src/ttf.cpp src/renpy.cpp src/unity_font.cpp \
  src/probe.cpp src/unreal.cpp src/zomboid.cpp src/fontsys.cpp

CORE_OBJ := $(patsubst src/%.cpp,$(BUILD)/%.o,$(CORE_SRC))
STB_OBJ  := $(BUILD)/stb_impl.o
ZSTD_OBJ := $(BUILD)/zstddeclib.o

all: dist/unitytl-cli dist/unitytl-web

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# stb implementation unit is C-style; compile without the C++ warnings noise.
$(STB_OBJ): src/stb_impl.cpp | $(BUILD)
	$(CXX) $(CXXSTD) $(OPT) -Ithird_party/stb -I/usr/include -c $< -o $@

$(ZSTD_OBJ): third_party/zstd/zstddeclib.c | $(BUILD)
	$(CC) $(OPT) -Ithird_party/zstd -c $< -o $@

dist/unitytl-cli: $(CORE_OBJ) $(STB_OBJ) $(ZSTD_OBJ) $(BUILD)/cli.o
	mkdir -p dist
	$(CXX) $(CXXSTD) $(OPT) $^ -o $@ $(LDFLAGS) $(LDLIBS)
	@echo "Xong: dist/unitytl-cli"

dist/unitytl-web: $(CORE_OBJ) $(STB_OBJ) $(ZSTD_OBJ) $(BUILD)/webgui.o $(BUILD)/webgui_html.o
	mkdir -p dist
	$(CXX) $(CXXSTD) $(OPT) $^ -o $@ $(LDFLAGS) $(LDLIBS)
	@echo "Xong: dist/unitytl-web"

# ---- tests ---------------------------------------------------------------
TEST_SRC := $(wildcard tests/*.cpp)
TEST_BIN := $(patsubst tests/%.cpp,$(BUILD)/tests/%,$(TEST_SRC))

tests: $(TEST_BIN)

$(BUILD)/tests:
	mkdir -p $(BUILD)/tests

$(BUILD)/tests/%: tests/%.cpp $(CORE_OBJ) $(STB_OBJ) $(ZSTD_OBJ) | $(BUILD)/tests
	$(CXX) $(CXXFLAGS) $< $(CORE_OBJ) $(STB_OBJ) $(ZSTD_OBJ) -o $@ $(LDFLAGS) $(LDLIBS)

clean:
	rm -rf $(BUILD) dist/unitytl-cli dist/unitytl-web

-include $(CORE_OBJ:.o=.d) $(BUILD)/cli.d $(BUILD)/webgui.d

.PHONY: all tests clean
