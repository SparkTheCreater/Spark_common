# Platform and toolchain
HOST_OS := $(shell uname -s)
TARGET_OS := $(HOST_OS)

ifeq ($(PLATFORM),rk3568)
    TARGET_OS := Linux
    RK3568_TOOLCHAIN ?= $(HOME)/4-tools/tool-chain/rk3568-gcc-9.3.0-buildroot-aarch64-toolchain
    TOOLCHAIN := $(RK3568_TOOLCHAIN)/bin/aarch64-buildroot-linux-gnu-
    ifneq ($(filter default undefined,$(origin CXX)),)
        CXX := $(TOOLCHAIN)g++
        # The bundled GCC host libraries must not affect host tools such as mv.
        COMM_CXX_ENV := LD_LIBRARY_PATH="$(RK3568_TOOLCHAIN)/lib$${LD_LIBRARY_PATH:+:$$LD_LIBRARY_PATH}"
    endif
    ifneq ($(filter default undefined,$(origin AR)),)
        AR := $(TOOLCHAIN)ar
    endif
endif

# Sources and flags
SRC_DIRS := src/common src/posix
ifeq ($(TARGET_OS),Linux)
    SRC_DIRS += src/linux
    COMM_CPPFLAGS := -D_GNU_SOURCE
else ifeq ($(TARGET_OS),Darwin)
    SRC_DIRS += src/macos
    COMM_CPPFLAGS := -D_DARWIN_C_SOURCE
else
    $(error Unsupported Makefile target: $(TARGET_OS))
endif

COMM_CPPFLAGS += -I./include -I./log/include -I./src
COMM_CXXFLAGS := -std=c++11 -Wall -Wextra -Werror -fPIC -pthread

BUILD_DIR := build/make
OBJ_DIR := $(BUILD_DIR)/obj
LIB_NAME := $(BUILD_DIR)/libcomm.a
SRCS_CPP := $(wildcard $(addsuffix /*.cpp,$(SRC_DIRS)))
OBJS := $(patsubst src/%.cpp,$(OBJ_DIR)/%.o,$(SRCS_CPP))
DEPS := $(OBJS:.o=.d)

all: $(LIB_NAME)

$(LIB_NAME): $(OBJS) $(wildcard $(SRC_DIRS))
	$(RM) $@.tmp
	$(AR) rcs $@.tmp $(OBJS)
	mv $@.tmp $@

$(OBJ_DIR)/%.o: src/%.cpp
	@mkdir -p $(@D)
	$(COMM_CXX_ENV) $(CXX) $(CPPFLAGS) $(COMM_CPPFLAGS) $(CXXFLAGS) $(COMM_CXXFLAGS) -MMD -MP -c $< -o $@

clean:
	$(RM) $(LIB_NAME) $(LIB_NAME).tmp $(wildcard $(OBJ_DIR)/*/*.o $(OBJ_DIR)/*/*.d)

-include $(DEPS)

.DELETE_ON_ERROR:
.PHONY: all clean
