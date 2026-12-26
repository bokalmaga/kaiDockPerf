DEVKITPRO ?= /opt/devkitpro
LIBOUNCE ?= $(DEVKITPRO)/libounce
KAIHEN_INCLUDE ?= ../third_party/kaihen/libkaihen/include
ULTRA_DIR ?= ../third_party/libultrahand

include $(LIBOUNCE)/switch2_cpu.mk

PREFIX := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-
TARGET := dockperf
OUT := build
VERSION ?= 1.0.3

ARCH := $(SWITCH2_CPU) -mtp=soft -fPIE
INC := -I../common -I../ui/source -I../backend/source -I$(KAIHEN_INCLUDE) -I$(LIBOUNCE)/include \
       -isystem $(ULTRA_DIR)/libtesla/include -isystem $(ULTRA_DIR)/libultra/include \
       -isystem $(ULTRA_DIR)/common -isystem stub_inc

COMMON_FLAGS := $(ARCH) -O2 -Wall -ffunction-sections -fdata-sections -MMD -MP \
                -D__SWITCH__ -D__SWITCH2__ -DULTRAHAND_OUNCE_BACKEND -DULTRAHAND_NO_CURL \
                -DAPP_VERSION=\"$(VERSION)\" $(INC)

CFLAGS := -std=gnu11 $(COMMON_FLAGS)
CXXFLAGS := -std=gnu++23 $(COMMON_FLAGS) -fno-exceptions -fno-rtti

LDFLAGS := $(ARCH) -specs=$(LIBOUNCE)/switch.specs -Wl,--gc-sections
LIBS := -L$(LIBOUNCE)/lib -lounce_core -lm

ULTRA_CPP := $(filter-out %/download_funcs.cpp,$(wildcard $(ULTRA_DIR)/libtesla/source/*.cpp $(ULTRA_DIR)/libultra/source/*.cpp))
ULTRA_OBJS := $(patsubst $(ULTRA_DIR)/%.cpp,$(OUT)/ultra/%.o,$(ULTRA_CPP))

C_SRCS := ../ui/source/client.c ../ui/source/rates.c ../backend/source/config.c $(ULTRA_DIR)/common/cJSON.c
C_OBJS := $(patsubst ../%.c,$(OUT)/shared/%.o,$(C_SRCS))

OBJS := $(OUT)/main.o $(C_OBJS) $(ULTRA_OBJS)

all: $(OUT)/$(TARGET).ovl

# Our own sources build with warnings as errors; the third-party library does not.
$(OUT)/main.o: CXXFLAGS += -Wextra -Wno-unused-parameter -Werror
$(filter-out %/cJSON.o,$(C_OBJS)): CFLAGS += -Wextra -Werror

$(OUT)/%.o: source/%.cpp
	@mkdir -p $(dir $@)
	$(PREFIX)g++ $(CXXFLAGS) -c $< -o $@

$(OUT)/shared/%.o: ../%.c
	@mkdir -p $(dir $@)
	$(PREFIX)gcc $(CFLAGS) -c $< -o $@

$(OUT)/shared/cJSON.o: $(ULTRA_DIR)/common/cJSON.c
	@mkdir -p $(dir $@)
	$(PREFIX)gcc $(CFLAGS) -c $< -o $@

$(OUT)/ultra/%.o: $(ULTRA_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(PREFIX)g++ $(CXXFLAGS) -c $< -o $@

$(OUT)/$(TARGET).elf: $(OBJS)
	@mkdir -p $(dir $@)
	$(PREFIX)g++ $(LDFLAGS) $^ $(LIBS) -o $@

$(OUT)/$(TARGET).nacp: Makefile
	@mkdir -p $(dir $@)
	$(DEVKITPRO)/tools/bin/nacptool --create "kaiDockPerf" "bokalmaga" "$(VERSION)" $@

$(OUT)/$(TARGET).ovl: $(OUT)/$(TARGET).elf $(OUT)/$(TARGET).nacp
	$(DEVKITPRO)/tools/bin/elf2nro $< $@ --nacp=$(OUT)/$(TARGET).nacp
	@printf 'ULTR2' >> $@

clean:
	rm -rf $(OUT)

-include $(OBJS:.o=.d)
.PHONY: all clean
