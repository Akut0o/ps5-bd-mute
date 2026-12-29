# PS5 BD-Mute v2.0.2
# Pinned SDK: ps5-payload-dev/sdk ca939c8d983adfce23df9d58d803695452424e3b
# See README.md and scripts/install-sdk.sh

PS5_PAYLOAD_SDK ?= /opt/ps5-payload-sdk
SDK_COMMIT      := ca939c8d983adfce23df9d58d803695452424e3b
SDK_REPO        := https://github.com/ps5-payload-dev/sdk.git

ifdef PS5_PAYLOAD_SDK
    include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
else
    $(error PS5_PAYLOAD_SDK is undefined)
endif

TARGET   := bd-mute.elf
SRC      := src/main.c src/log.c src/config.c src/platform.c src/net.c src/guard.c
OBJ      := $(SRC:.c=.o)

CFLAGS   := -O2 -Wall -Wextra -Werror -Isrc
LDFLAGS  := -Wl,--gc-sections

.PHONY: all clean sdk-check host-test

all: sdk-check $(TARGET)

sdk-check:
	@if [ ! -x "$(PS5_PAYLOAD_SDK)/bin/prospero-clang" ]; then \
	  echo "PS5 payload SDK not found at $(PS5_PAYLOAD_SDK)"; \
	  echo "Run: sudo scripts/install-sdk.sh"; \
	  exit 1; \
	fi

$(TARGET): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

src/%.o: src/%.c src/bdmute.h
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(TARGET) $(OBJ)

# Host-side parser smoke test (does not need the PS5 SDK).
host-test:
	$(MAKE) -C tests host-test
