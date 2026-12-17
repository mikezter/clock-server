# Builds the simulator into sim/build: animsim (C++, see host/Makefile) and
# the Go tools sources and view.

.PHONY: all clean test
all:
	$(MAKE) -C host
	go build -o build/ ./sources ./view

test:
	$(MAKE) -C host test

clean:
	$(MAKE) -C host clean
	rm -f build/sources build/view
