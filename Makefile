# ============================================================================
#  INIx - INI files with rules and a graphical editor, in C++11.
#  SPDX-License-Identifier: MIT
# ----------------------------------------------------------------------------
#  make            build/lib/libinix.a and bin/inix
#  make test       every tests/test_*.cpp
#  make install    bin/inix, the library and the headers under $(PREFIX)
#  Variables: CXX, CXXFLAGS, PREFIX
# ============================================================================
CXXFLAGS ?= -O2
CXXFLAGS += -std=c++11 -Wall -Wextra -Wpedantic -MMD -MP -Iinclude -Isrc -Ibuild/gen -pthread
PREFIX ?= /usr/local

SRCS  := $(wildcard src/*.cpp)
OBJS  := $(SRCS:src/%.cpp=build/%.o)
LIB   := build/lib/libinix.a
TESTS := $(patsubst tests/%.cpp,build/%,$(wildcard tests/test_*.cpp))
WEB   := web/inix-editor.js web/inix-editor.css web/inix-page.html

all: $(LIB) bin/inix

build/gen/Assets.h: $(WEB) build/embed
	@mkdir -p $(@D)
	build/embed $@ $(WEB)
build/embed: tools/embed.cpp
	@mkdir -p $(@D)
	$(CXX) -std=c++11 -O1 $< -o $@
build/Editor.o: build/gen/Assets.h
build/%.o: src/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(LIB): $(OBJS)
	@mkdir -p $(@D)
	rm -f $@
	$(AR) rcs $@ $^
bin/inix: tools/inix.cpp $(LIB)
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -MF build/inix.d $< $(LIB) -o $@ $(LDFLAGS)
build/test_%: tests/test_%.cpp $(LIB)
	$(CXX) $(CXXFLAGS) $< $(LIB) -o $@ $(LDFLAGS)

test: $(TESTS) bin/inix
	@set -e; for t in $(TESTS); do $$t; done

install: all
	install -d $(PREFIX)/bin $(PREFIX)/lib $(PREFIX)/include/inix
	install -m 755 bin/inix $(PREFIX)/bin/
	install -m 644 $(LIB) $(PREFIX)/lib/
	install -m 644 include/inix/*.h $(PREFIX)/include/inix/

clean:
	rm -rf build bin

.PHONY: all test install clean
-include $(wildcard build/*.d)
