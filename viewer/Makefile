SDCC    = sdcc
AS      = sdasz80
MAKEBIN = makebin
CFLAGS  = -mz80 --sdcccall 1 --std-c99 --opt-code-speed
LDFLAGS = -mz80 --sdcccall 1 --no-std-crt0 --code-loc 0x0100 --data-loc 0x8000
OBJS    = crt0.rel viewer.rel bios.rel raster.rel lzsc_decode_ram.rel

.PHONY: all clean
all: HRMC.COM

viewer.rel: lzsc_decode_ram.h

%.rel: %.s
	$(AS) -plosgff $@ $<

%.rel: %.c
	$(SDCC) $(CFLAGS) -c -o $@ $<

raster.ihx: $(OBJS)
	$(SDCC) $(LDFLAGS) -o $@ $(OBJS)

HRMC.COM: raster.ihx
	$(MAKEBIN) -p -o 256 $< $@

clean:
	rm -f *.rel *.asm *.lst *.sym *.map *.noi *.lk *.ihx *.rst HRMC.COM RASTER.COM
