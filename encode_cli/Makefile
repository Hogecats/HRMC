CC         ?= cc
CFLAGS     ?= -O2 -std=c11
PNG_CONFIG ?= libpng-config
PNG_CFLAGS ?= $(shell $(PNG_CONFIG) --cflags)
PNG_LIBS   ?= $(shell $(PNG_CONFIG) --ldflags)

# Embedding applications only need these three core sources and headers.
CORE_SRC = hrmc.c quantize.c lzsc_encode.c
CORE_HDR = hrmc.h quantize.h lzsc_encode.h

.PHONY: all clean test
all: hrmc_encode

hrmc_encode: main.c $(CORE_SRC) $(CORE_HDR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PNG_CFLAGS) $(LDFLAGS) main.c $(CORE_SRC) $(PNG_LIBS) $(LDLIBS) -o $@

test: test_core
	./test_core

test_core: tests/test_core.c $(CORE_SRC) $(CORE_HDR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -I. $(LDFLAGS) tests/test_core.c $(CORE_SRC) $(LDLIBS) -o $@

clean:
	rm -f hrmc_encode test_core
