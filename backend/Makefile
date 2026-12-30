# DockPerf's backend plugin, build/dockperf.nso. Run from the repository root:
#   make -C backend DEVKITPRO=/opt/devkitpro
.DEFAULT_GOAL := all

DEVKITPRO ?= /opt/devkitpro
DEVKITA64 ?= $(DEVKITPRO)/devkitA64
CPU_MK := $(DEVKITPRO)/libounce/switch2_cpu.mk
ifeq ($(wildcard $(CPU_MK)),)
$(error Missing $(CPU_MK). Set DEVKITPRO to an ounce-devkit installation)
endif
include $(CPU_MK)

# The devkit's libkaihen predates ro:dmnt's application memory commands; its headers are
# inline-only, so the reference checkout's newer ones are used. The plugin runtime is unchanged.
KAIHEN_INCLUDE ?= ../third_party/kaihen/libkaihen/include

TARGET := dockperf
BUILD := build
KAIHEN_SRC := ../third_party/kaihen/libkaihen/source
SOURCES := main services clocks sensors ipc mailbox config hold policy logsink seen apm_boost apm_io_switch
CC := $(DEVKITA64)/bin/aarch64-none-elf-gcc
CXX := $(DEVKITA64)/bin/aarch64-none-elf-g++
ELF2NSO := $(DEVKITPRO)/tools/bin/elf2nso
ARCH := $(SWITCH2_CPU) -mtp=soft -fPIE
CPPFLAGS += -D__SWITCH__ -D__SWITCH2__ -I../common -I$(KAIHEN_INCLUDE) -I$(KAIHEN_SRC) \
    -I$(DEVKITPRO)/portlibs/switch2/include -I$(DEVKITPRO)/libounce/include
CFLAGS += $(ARCH) -std=gnu11 -O2 -Wall -Wextra -Wformat=2 -Werror \
    -ffunction-sections -fdata-sections -MMD -MP
CXXFLAGS += $(ARCH) -std=gnu++23 -O2 -Wall -Wextra -fno-exceptions -fno-rtti \
    -ffunction-sections -fdata-sections -MMD -MP
LDFLAGS += $(ARCH) -specs=$(DEVKITPRO)/libounce/switch.specs -Wl,--gc-sections
LDLIBS += -L$(DEVKITPRO)/portlibs/switch2/lib -L$(DEVKITPRO)/libounce/lib -lounce_core

OBJECTS := $(SOURCES:%=$(BUILD)/%.o) $(BUILD)/plugin_runtime.o $(BUILD)/plugin_server.o

all: $(BUILD)/$(TARGET).nso

$(BUILD):
	mkdir -p $@

$(BUILD)/%.o: source/%.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: $(KAIHEN_SRC)/%.cpp | $(BUILD)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJECTS)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/$(TARGET).nso: $(BUILD)/$(TARGET).elf
	$(ELF2NSO) $< $@

clean:
	rm -rf $(BUILD)

-include $(OBJECTS:.o=.d)
.PHONY: all clean
