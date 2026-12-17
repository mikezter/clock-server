# Builds sim/build/animsim from the real component sources plus the stubs.
# A new animation: add its directory to ANIMS and register it in main.cpp.

ROOT     := ../..
ANIMS    := matrix_rain tetris snake life maze cube lava breakout pong cave_flyer invaders game_2048
# The panel's transition code is shared with the device; the rest of the
# panel component needs ESPHome and is not built here.
SRCS     := main.cpp $(ROOT)/components/obegraensad_panel/transition.cpp \
            $(foreach a,$(ANIMS),$(wildcard $(ROOT)/components/$(a)/*.cpp))
HDRS     := $(wildcard ../stubs/esphome/*/*.h ../stubs/esphome/components/*/*.h) \
            $(wildcard $(ROOT)/components/obegraensad_panel/*.h) \
            $(foreach a,$(ANIMS),$(wildcard $(ROOT)/components/$(a)/*.h))
OUT      := ../build/animsim
TEST_OUT := ../build/game_test
TEST_SRCS := game_test.cpp $(ROOT)/components/tetris/tetris.cpp $(ROOT)/components/snake/snake.cpp \
             $(ROOT)/components/breakout/breakout.cpp $(ROOT)/components/pong/pong.cpp \
             $(ROOT)/components/cave_flyer/cave_flyer.cpp $(ROOT)/components/invaders/invaders.cpp \
             $(ROOT)/components/game_2048/game_2048.cpp
CXX      ?= g++
CXXFLAGS ?= -std=gnu++20 -O2 -Wall -Wextra -Wno-unused-parameter
CPPFLAGS += -I../stubs -I$(ROOT)/components
ifdef PLANES
CPPFLAGS += -DOBEGRAENSAD_BCM_PLANES=$(PLANES)
endif
ifdef TONE_CURVE
CPPFLAGS += -DOBEGRAENSAD_TONE_CURVE=$(TONE_CURVE)
endif

$(OUT): $(SRCS) $(HDRS) Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -o $@ $(SRCS)

$(TEST_OUT): $(TEST_SRCS) $(HDRS) Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -o $@ $(TEST_SRCS)

.PHONY: clean test
test: $(TEST_OUT)
	$(TEST_OUT)

clean:
	rm -f $(OUT) $(TEST_OUT)
