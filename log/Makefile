# 编译器设置
CC = gcc
CXX = g++

# 平台配置
ifeq ($(PLATFORM),rk3568)
    CC = /home/sun/Project/RK356X_2201/buildroot/output/rockchip_rk356x_nvr/host/bin/aarch64-buildroot-linux-gnu-gcc
    CXX = /home/sun/Project/RK356X_2201/buildroot/output/rockchip_rk356x_nvr/host/bin/aarch64-buildroot-linux-gnu-g++
else ifeq ($(PLATFORM),hisi3536)
    CC = /home/sun/2-compile/hisi-linux/x86-arm/arm-hisiv400-linux/bin/arm-hisiv400-linux-gnueabi-gcc
    CXX = /home/sun/2-compile/hisi-linux/x86-arm/arm-hisiv400-linux/bin/arm-hisiv400-linux-gnueabi-g++
	LDFLAGS += -lpthread -lrt
endif

CXXFLAGS = -std=c++11 -Wall -fPIC -g -pthread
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
	ar rcs $@ $^

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf $(OBJ_DIR) $(LIB_NAME)

.PHONY: all clean
