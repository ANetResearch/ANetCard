# Host build of anetlite: unit tests (golden vectors of ANetCore v0.16.2) and
# the anetlite command-line client. Works with GCC on Linux and Clang on macOS.
#
#   make test                       build and run the tests (GNU ld: the heap
#                                   accounting wraps malloc with --wrap)
#   make cli                        build the CLI (needs libcurl headers)
#   ANETCORE_REPO=<path> make test  where the ANetCore repository is
#
# The golden vectors are read from a v0.16.2 export of the ANetCore
# repository (ANetCore is the version ANet 0.3.9 pins); the export is made
# into build/anetcore with git archive. This library's own vectors (ANet
# connectivity v2) are in tests/testdata and tests/cborb.h; oracle/ (Go)
# regenerates tests/testdata/grant-v2-1.json against the export, and
# oracle/k4/gen.sh regenerates tests/testdata/k4-1.json against ANetCore
# wp/v4-core 3deafe4 (Open on inner key 14 and keys of 64 and above).

ANETCORE_REPO ?= /data/projs/anet-dev/ANetCore
ANETCORE_TAG  ?= v0.16.2
BUILD := build
CXX ?= c++
CC ?= cc
CXXFLAGS ?= -O2 -g
CFLAGS ?= -O2 -g
WARN := -Wall -Wextra -Wno-unused-parameter
INC := -I../include -I../src -I../third_party/monocypher
CXXFLAGS += -std=c++17 $(WARN) $(INC) -fno-exceptions -fno-rtti
CFLAGS += -std=c99 $(INC)

LIB_SRC := $(wildcard ../src/*.cc)
LIB_OBJ := $(patsubst ../src/%.cc,$(BUILD)/lib/%.o,$(LIB_SRC))
MC_OBJ := $(BUILD)/mc/monocypher.o $(BUILD)/mc/monocypher-ed25519.o
TEST_SRC := $(wildcard tests/*.cc)
TEST_OBJ := $(patsubst tests/%.cc,$(BUILD)/tests/%.o,$(TEST_SRC))

.PHONY: all test cli clean
all: test

$(BUILD)/lib/%.o: ../src/%.cc $(wildcard ../src/*.h) $(wildcard ../include/anetlite/*.h)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/mc/%.o: ../third_party/monocypher/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/tests/%.o: tests/%.cc $(wildcard tests/*.h) $(wildcard ../src/*.h) $(wildcard ../include/anetlite/*.h)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -frtti -fexceptions -c $< -o $@

WRAP := -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free
$(BUILD)/anetlite_tests: $(LIB_OBJ) $(MC_OBJ) $(TEST_OBJ)
	$(CXX) $^ $(WRAP) -o $@

$(BUILD)/anetcore/.done:
	@mkdir -p $(BUILD)/anetcore
	git -C $(ANETCORE_REPO) archive $(ANETCORE_TAG) | tar -x -C $(BUILD)/anetcore
	@touch $@

test: $(BUILD)/anetlite_tests $(BUILD)/anetcore/.done
	ANETCORE_DIR=$(BUILD)/anetcore ./$(BUILD)/anetlite_tests

CLI_SRC := cli/anetlite_cli.cc cli/transport_curl.cc
$(BUILD)/anetlite: $(LIB_OBJ) $(MC_OBJ) $(CLI_SRC) $(wildcard cli/*.h)
	$(CXX) $(CXXFLAGS) $(CLI_SRC) $(LIB_OBJ) $(MC_OBJ) -lcurl -o $@

cli: $(BUILD)/anetlite

clean:
	rm -rf $(BUILD)
