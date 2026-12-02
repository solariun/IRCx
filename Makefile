# ============================================================================
#  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
#  SPDX-License-Identifier: MIT
# ----------------------------------------------------------------------------
#  make            the libraries (build/lib) and bin/ircx
#  make test       every tests/test_*.cpp, then check-no-render
#  make install    bin/ircx to $(PREFIX)/bin (default /usr/local)
#  Variables: CXX, CXXFLAGS, PREFIX, GRAPHICX=path (default external/Graphicx:
#  the TUI's widgets), QBX=path (default external/qbx: the script language,
#  its Core11 engine)
# ============================================================================
GRAPHICX ?= external/Graphicx
QBX ?= external/qbx
CXXFLAGS ?= -O2
CXXFLAGS += -std=c++11 -Wall -Wextra -Wpedantic -MMD -MP -Isrc -I$(QBX)/include -pthread
APPFLAGS := -I$(GRAPHICX)/include -isystem $(GRAPHICX)/third_party
LDLIBS := -pthread
PREFIX ?= /usr/local

CORE_SRCS := $(wildcard src/util/*.cpp src/json/*.cpp src/config/*.cpp src/net/*.cpp src/irc/*.cpp)
SVC_SRCS  := $(wildcard src/script/*.cpp src/tools/*.cpp src/mcp/*.cpp src/ai/*.cpp src/runtime/*.cpp)
APP_SRCS  := $(filter-out src/app/main.cpp,$(wildcard src/app/*.cpp))
GFX_SRCS  := $(wildcard $(GRAPHICX)/src/*.cpp)

LIB_CORE := build/lib/libircx.a
LIB_SVC  := build/lib/libircx-services.a
LIB_QBX  := build/lib/libqbx11.a
LIB_APP  := build/lib/libircx-app.a
LIB_GFX  := build/lib/libgraphicx.a
# (link order: users before what they use)
LIBS := $(LIB_SVC) $(LIB_QBX) $(LIB_CORE)

TESTS := $(patsubst tests/%.cpp,bin/%,$(wildcard tests/test_*.cpp))

.PHONY: all libs test install clean check-no-render
.SECONDARY:
all: libs bin/ircx
libs: $(LIBS) $(LIB_APP)

$(LIB_CORE): $(patsubst %.cpp,build/%.o,$(CORE_SRCS))
	@mkdir -p $(dir $@)
	rm -f $@ && ar rcs $@ $^

$(LIB_SVC): $(patsubst %.cpp,build/%.o,$(SVC_SRCS))
	@mkdir -p $(dir $@)
	rm -f $@ && ar rcs $@ $^

$(LIB_QBX): build/qbx/core11.o
	@mkdir -p $(dir $@)
	rm -f $@ && ar rcs $@ $^

$(LIB_APP): $(patsubst %.cpp,build/%.o,$(APP_SRCS))
	@mkdir -p $(dir $@)
	rm -f $@ && ar rcs $@ $^

$(LIB_GFX): $(patsubst $(GRAPHICX)/%.cpp,build/gfx/%.o,$(GFX_SRCS))
	@mkdir -p $(dir $@)
	rm -f $@ && ar rcs $@ $^

build/qbx/core11.o: $(QBX)/src/core11/core11.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/gfx/%.o: $(GRAPHICX)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(APPFLAGS) -c $< -o $@

build/src/app/%.o: src/app/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(APPFLAGS) -c $< -o $@

build/tests/test_tui.o: tests/test_tui.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(APPFLAGS) -c $< -o $@

build/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

bin/ircx: build/src/app/main.o $(LIB_APP) $(LIBS) $(LIB_GFX)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) $^ $(LDLIBS) -o $@

bin/test_tui: build/tests/test_tui.o $(LIB_APP) $(LIBS) $(LIB_GFX)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) $^ $(LDLIBS) -o $@

bin/test_%: build/tests/test_%.o $(LIBS)
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) $^ $(LDLIBS) -o $@

test: $(TESTS) check-no-render
	@mkdir -p build/logs; for t in $(TESTS); do echo "== $$t"; log=build/logs/$${t#bin/}.log; \
	  if ./$$t > $$log 2>&1; then tail -1 $$log; else cat $$log; exit 1; fi; done

# The program draws nothing itself: every cell comes from Graphicx widgets.
check-no-render:
	@if grep -nE '\b(Painter|Canvas|Surface|DotCanvas)\b|: *public +(gfx::ui::)?Widget\b|onDrawBackground|onDrawOverlay|onLayout' src/app/*.cpp src/app/*.h 2>/dev/null; then \
	  echo "check-no-render: drawing code in src/app (use Graphicx widgets and layouts)"; exit 1; \
	else echo "check-no-render: src/app has no drawing code"; fi

install: bin/ircx
	install -d $(PREFIX)/bin
	install -m 755 bin/ircx $(PREFIX)/bin/ircx

clean:
	rm -rf build bin

-include $(shell find build -name '*.d' 2>/dev/null)
