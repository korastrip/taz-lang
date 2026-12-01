BUILD ?= build
CC ?= cc
CFLAGS_STRICT = -std=c99 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror
CFLAGS ?= -O2 -g
CFLAGS_EXTRA ?=
LDFLAGS_EXTRA ?=

SRCS = src/util.c src/diag.c src/lexer.c src/parser.c src/types.c src/check.c src/main.c
OBJS = $(SRCS:src/%.c=$(BUILD)/obj/%.o)

all: $(BUILD)/taz

$(BUILD)/taz: $(OBJS)
	$(CC) $(CFLAGS) $(CFLAGS_EXTRA) -o $@ $(OBJS) $(LDFLAGS_EXTRA)

$(BUILD)/obj/%.o: src/%.c src/taz.h src/util.h
	@mkdir -p $(BUILD)/obj
	$(CC) $(CFLAGS_STRICT) $(CFLAGS) $(CFLAGS_EXTRA) -c $< -o $@

test: $(BUILD)/taz
	@test -x scripts/run_tests.sh || { echo "scripts/run_tests.sh missing (tests owner)"; exit 1; }
	scripts/run_tests.sh $(BUILD)/taz

quality: $(BUILD)/taz
	@test -x scripts/quality.sh || { echo "scripts/quality.sh missing (tests owner)"; exit 1; }
	scripts/quality.sh $(BUILD)/taz

fuzz: $(BUILD)/taz
	@test -x scripts/fuzz.sh || { echo "scripts/fuzz.sh missing (tests owner)"; exit 1; }
	scripts/fuzz.sh $(BUILD)/taz

clean:
	rm -rf $(BUILD)

.PHONY: all test quality fuzz clean
