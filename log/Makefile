# Compiler and toolchain settings
CC ?= gcc
CXX ?= g++
AR ?= ar

# Cross-compilation platform presets (override toolchain prefix as needed)
ifeq ($(PLATFORM),rk3568)
    RK3568_TOOLCHAIN ?= $(HOME)/4-tools/tool-chain/rk3568-gcc-9.3.0-buildroot-aarch64-toolchain
    TOOLCHAIN_PREFIX ?= $(RK3568_TOOLCHAIN)/bin/aarch64-buildroot-linux-gnu-
    CC = $(TOOLCHAIN_PREFIX)gcc
    CXX = $(TOOLCHAIN_PREFIX)g++
    AR = $(TOOLCHAIN_PREFIX)ar
else ifeq ($(PLATFORM),hisi3536)
    HISI3536_TOOLCHAIN ?= /opt/hisi-linux/x86-arm/arm-hisiv400-linux
    TOOLCHAIN_PREFIX ?= $(HISI3536_TOOLCHAIN)/bin/arm-hisiv400-linux-gnueabi-
    CC = $(TOOLCHAIN_PREFIX)gcc
    CXX = $(TOOLCHAIN_PREFIX)g++
    AR = $(TOOLCHAIN_PREFIX)ar
    LDFLAGS += -lpthread -lrt
endif

CXXFLAGS = -std=c++11 -Wall -Wextra -fPIC -g -pthread -funwind-tables -fasynchronous-unwind-tables
CXXFLAGS += -I./include -I../include

LIB_NAME = libcomm_log.a
SRC_DIR = src
OBJ_DIR = obj

SRCS_CPP = $(wildcard $(SRC_DIR)/*.cpp)
OBJS = $(patsubst $(SRC_DIR)/%.cpp,$(OBJ_DIR)/%.o,$(SRCS_CPP))

all: create_dirs $(LIB_NAME)

create_dirs:
	@mkdir -p $(OBJ_DIR)

$(LIB_NAME): $(OBJS)
	$(AR) rcs $@ $^

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf $(OBJ_DIR) $(LIB_NAME)

.PHONY: all clean create_dirs
