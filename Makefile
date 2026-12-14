CC      := gcc
CFLAGS  ?= -Wall -Wextra -O2 -g -std=c11 -D_GNU_SOURCE
CFLAGS  += -Iinclude -pthread
LDLIBS  += -pthread -lrt

TARGET  := campuscompute
SRCS    := $(wildcard src/*.c)
OBJS    := $(SRCS:src/%.c=build/%.o)
ZIPNAME := CampusCompute.zip

.PHONY: all clean distclean run test zip help

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)
	@echo "Build OK -> ./$(TARGET)  (try: ./$(TARGET) help)"

build/%.o: src/%.c $(wildcard include/*.h) | build
	$(CC) $(CFLAGS) -c $< -o $@

build:
	mkdir -p build

run: $(TARGET)
	./$(TARGET) run-all

test: $(TARGET)
	bash tests/run_tests.sh

clean:
	-@[ -x ./$(TARGET) ] && ./$(TARGET) cleanup >/dev/null 2>&1 || true
	rm -rf build $(TARGET)

distclean: clean
	rm -rf logs/*.log $(ZIPNAME)

zip: distclean
	cd .. && zip -r $(notdir $(CURDIR))/$(ZIPNAME) $(notdir $(CURDIR)) -x '*/build/*' '*/$(TARGET)' '*.zip'
	unzip -t $(ZIPNAME)

help:
	@echo "make         build ./$(TARGET)"
	@echo "make run     integrated run of all modules"
	@echo "make test    automated test suite"
	@echo "make clean   remove build output + stale IPC objects"
	@echo "make zip     create and integrity-check the submission ZIP"
