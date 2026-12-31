PJPROJECT ?= $(abspath ../pjproject)
include $(PJPROJECT)/build.mak

all: build/voip_cli
build:
	mkdir -p build
build/voip.o: voip.c voip.h | build
	$(APP_CC) -std=c99 -Wall -Wextra $(APP_CFLAGS) -c $< -o $@
build/voip_cli: cli.cpp build/voip.o
	$(APP_CXX) -std=c++11 -Wall -Wextra $(APP_CXXFLAGS) $^ -o $@ $(APP_LDFLAGS) $(APP_LDLIBS) -pthread
.PHONY: all
