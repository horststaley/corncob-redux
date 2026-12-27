# Corncob Redux for the Nintendo 64, built with libdragon: see README.md. The PC and Mac builds (CMakeLists.txt) don't
# use this file, nor this file them; it compiles the game's sources as the PC build lists them, with the N64's own
# platform layer from src/ here in place of the PC's.
#
#   make N64_INST=/path/to/libdragon/toolchain           corncob.z64, to play
#   make N64_INST=... corncob-benchmark.z64              a ROM that flies the benchmark as it starts
#   make N64_INST=... corncob-stills.z64                 the benchmark, holding the frames README.md's stills show
#   make N64_INST=... corncob-profile.z64                the benchmark, sampling where the airfield's flight spends its time

ifeq ($(strip $(N64_INST)),)
$(error N64_INST must name the libdragon toolchain's folder: see README.md)
endif

REPO := $(abspath $(CURDIR)/../..)
PORT := $(CURDIR)
BUILD_DIR := build
SOURCE_DIR := $(PORT)
N64_MKDFS_ROOT := $(BUILD_DIR)/filesystem

include $(N64_INST)/include/n64.mk

N64_ROM_TITLE = "Corncob Redux"
N64_ROM_EXPANSIONPAK = required
N64_ROM_CONTROLLER1 = n64

# The game's own sources: corncob_core's, as CMakeLists.txt lists them, but for the threads that draw bands of rows, which
# the N64 has none of.
CORE_SOURCES := $(filter-out src/graphics/band_workers.cpp,\
  $(shell sed -n '/^add_library(corncob_core STATIC/,/^)/p' $(REPO)/CMakeLists.txt | grep -E '^ *src/.*\.cpp$$'))
PORT_SOURCES := src/main.cpp src/assets.cpp src/band_workers.cpp src/rdp_backend.cpp

# The assets a flight can read from the cartridge, each as assets/ has it; the music stays out.
ASSETS := cockpit.img engine.dat front_end.dat documentation.dat other_worlds.dat \
  white_sands.cct morning.cct dusk.cct wasteland.cct white_sands.twr morning.twr dusk.twr wasteland.twr \
  $(addprefix models/,control_tower.model aircraft.model generator_orb.model radar_dish.model radar_base.model platform.model \
    survey_marker.model tower_doorway.model experimental_aircraft.model rescue_van.model) \
  $(addprefix worlds/cobworks/,cobworks.cct cobworks.twr cobworks.scenery alien.model vacuum.model) \
  $(addprefix worlds/snowmall/,snowmall.cct snowmall.twr snowmall.scenery)

# The game is C++26, compiled as the PC's release builds compile it; the platform layer is GNU C++, as libdragon's headers
# want, and keeps its checks. On the N64 newlib makes int32_t a long; the PC's is an int, and the game's code mixes the
# two in std::min and std::max, so it is an int here too. The include folder stands in for the threads' locks. -O3 and -Os
# were no faster in ares (README.md).
CORNCOB_CXXFLAGS := -march=vr4300 -mtune=vr4300 -mabi=o64 -I$(PORT)/include -I$(N64_INCLUDEDIR) -include ktls.h \
  -I$(REPO)/src -I$(REPO) -DN64 -DVECTORSTORM_NO_BOOST -DLIBDRAGON_PREVIEW=$(LIBDRAGON_PREVIEW) \
  -U__INT32_TYPE__ -D__INT32_TYPE__=int -U__UINT32_TYPE__ '-D__UINT32_TYPE__=unsigned int' \
  -U__INT_LEAST32_TYPE__ -D__INT_LEAST32_TYPE__=int -U__UINT_LEAST32_TYPE__ '-D__UINT_LEAST32_TYPE__=unsigned int' \
  -O2 -g -ffunction-sections -fdata-sections -falign-functions=32 -Wall -Wno-cpp -MMD

CORE_OBJECTS := $(patsubst src/%.cpp,$(BUILD_DIR)/game/%.o,$(CORE_SOURCES))
PORT_OBJECTS := $(patsubst src/%.cpp,$(BUILD_DIR)/port/%.o,$(PORT_SOURCES))
BENCHMARK_OBJECT := $(BUILD_DIR)/port/main-benchmark.o
STILLS_OBJECT := $(BUILD_DIR)/port/main-stills.o
PROFILE_OBJECT := $(BUILD_DIR)/port/main-profile.o
# The game's RSP commands, which n64.mk assembles as RSP code by the file's name.
RSP_OBJECT := $(BUILD_DIR)/src/rsp_corncob.o
DFS_FILES := $(addprefix $(N64_MKDFS_ROOT)/,$(ASSETS))

all: corncob.z64
.PHONY: all clean

# The MIPS compiler sees an unset optional (session.cpp) and a sort past two entries (scene.cpp) that the code rules out.
$(CORE_OBJECTS): $(BUILD_DIR)/game/%.o: $(REPO)/src/%.cpp
	@mkdir -p $(dir $@)
	@echo "    [CXX] src/$*.cpp"
	$(N64_CXX) -c -std=c++26 -DNDEBUG $(CORNCOB_CXXFLAGS) -Wno-maybe-uninitialized -Wno-array-bounds -o $@ $<

$(PORT_OBJECTS): $(BUILD_DIR)/port/%.o: $(PORT)/src/%.cpp
	@mkdir -p $(dir $@)
	@echo "    [CXX] ports/n64/src/$*.cpp"
	$(N64_CXX) -c -std=gnu++26 $(CORNCOB_CXXFLAGS) -o $@ $<

$(BENCHMARK_OBJECT): $(PORT)/src/main.cpp
	@mkdir -p $(dir $@)
	@echo "    [CXX] ports/n64/src/main.cpp (benchmark)"
	$(N64_CXX) -c -std=gnu++26 $(CORNCOB_CXXFLAGS) -DCORNCOB_N64_BENCHMARK -o $@ $<

$(STILLS_OBJECT): $(PORT)/src/main.cpp
	@mkdir -p $(dir $@)
	@echo "    [CXX] ports/n64/src/main.cpp (stills)"
	$(N64_CXX) -c -std=gnu++26 $(CORNCOB_CXXFLAGS) -DCORNCOB_N64_BENCHMARK -DCORNCOB_N64_STILLS -o $@ $<

$(PROFILE_OBJECT): $(PORT)/src/main.cpp
	@mkdir -p $(dir $@)
	@echo "    [CXX] ports/n64/src/main.cpp (profile)"
	$(N64_CXX) -c -std=gnu++26 $(CORNCOB_CXXFLAGS) -DCORNCOB_N64_BENCHMARK -DCORNCOB_N64_PROFILE -o $@ $<

$(DFS_FILES): $(N64_MKDFS_ROOT)/%: $(REPO)/assets/%
	@mkdir -p $(dir $@)
	cp $< $@

$(BUILD_DIR)/corncob.dfs: $(DFS_FILES)

# The frame timer's clock: see main.cpp.
LDFLAGS += --wrap=_ZNSt6chrono3_V212steady_clock3nowEv

# The functions the profile finds the most time in go first, each part of the frame's together, as hot-sections.txt lists
# them (tools/hot_sections.py makes it from a profile): libdragon's link script with them before the rest of the code.
ORDERED_LD := $(BUILD_DIR)/n64-ordered.ld
$(ORDERED_LD): $(N64_LIBDIR)/n64.ld $(PORT)/hot-sections.txt
	@mkdir -p $(dir $@)
	awk 'FILENAME == ARGV[1] {hot = hot "        *(" $$0 ")\n"; next} /^ *\*\(\.text\)$$/ {printf "%s", hot} {print}' $(PORT)/hot-sections.txt $< > $@
N64_LDFLAGS := $(subst -Tn64.ld,-T$(ORDERED_LD),$(N64_LDFLAGS))
$(BUILD_DIR)/corncob.elf $(BUILD_DIR)/corncob-benchmark.elf $(BUILD_DIR)/corncob-stills.elf $(BUILD_DIR)/corncob-profile.elf: $(ORDERED_LD)

# The measuring ROMs take the port's objects but for its main, and a main of their own.
MEASURING_OBJECTS := $(CORE_OBJECTS) $(RSP_OBJECT) $(filter-out $(BUILD_DIR)/port/main.o,$(PORT_OBJECTS))
$(BUILD_DIR)/corncob.elf: $(CORE_OBJECTS) $(RSP_OBJECT) $(PORT_OBJECTS)
$(BUILD_DIR)/corncob-benchmark.elf: $(MEASURING_OBJECTS) $(BENCHMARK_OBJECT)
$(BUILD_DIR)/corncob-stills.elf: $(MEASURING_OBJECTS) $(STILLS_OBJECT)
$(BUILD_DIR)/corncob-profile.elf: $(MEASURING_OBJECTS) $(PROFILE_OBJECT)

corncob.z64: $(BUILD_DIR)/corncob.dfs
corncob-benchmark.z64: N64_ROM_TITLE = "Corncob Benchmark"
corncob-benchmark.z64: $(BUILD_DIR)/corncob.dfs
corncob-stills.z64: N64_ROM_TITLE = "Corncob Stills"
corncob-stills.z64: $(BUILD_DIR)/corncob.dfs
corncob-profile.z64: N64_ROM_TITLE = "Corncob Profile"
corncob-profile.z64: $(BUILD_DIR)/corncob.dfs

clean:
	rm -rf $(BUILD_DIR) corncob.z64 corncob-benchmark.z64 corncob-stills.z64 corncob-profile.z64

-include $(wildcard $(BUILD_DIR)/*/*.d $(BUILD_DIR)/*/*/*.d)
