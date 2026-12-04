LOCAL_PATH := $(call my-dir)

CORE_DIR := $(LOCAL_PATH)/../..
XMIL_PATH := $(CORE_DIR)

include $(CORE_DIR)/libretro/Makefile.common

COREFLAGS := -std=gnu99 -DINLINE=inline -D__LIBRETRO__ $(INCFLAGS)

GIT_VERSION := " $(shell git rev-parse --short HEAD || echo unknown)"
ifneq ($(GIT_VERSION)," unknown")
	COREFLAGS += -DGIT_VERSION=\"$(GIT_VERSION)\"
endif

# Variant builds: ndk-build CORE_NAME=x1_tape (default x1) changes the
# library_name reported to RetroArch, so several builds of this core can
# be told apart in the frontend. Rename the built libretro.so to
# $(CORE_NAME)_libretro_android.so when installing a variant.
# No spaces in CORE_NAME.
CORE_NAME ?= x1
COREFLAGS += -DXMIL_CORE_NAME=\"$(CORE_NAME)\"

include $(CLEAR_VARS)
LOCAL_MODULE    := retro
LOCAL_SRC_FILES := $(SOURCES_C)
LOCAL_CFLAGS    := $(COREFLAGS)
include $(BUILD_SHARED_LIBRARY)
