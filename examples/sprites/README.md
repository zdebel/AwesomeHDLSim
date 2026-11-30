# 65C02 + TMS9918A

A small computer in SystemVerilog, drawing sprites on a VGA monitor.

```sh
build/gui/ahs-gui examples/sprites/sprites.ahs.json
```

Press F5, click the board, and fly the ship with the arrow keys; X doubles its speed and R
resets. A hit turns the border red and counts on the LEDs; LED 7 shows the video processor's
collision flag. The Memory tab has saved views of the character screen, the video memory and
the RAM.

A frame is about 210,000 clock cycles, so expect a few frames per second.

## Files

| File | Contents |
|---|---|
| `computer.sv` | memory map, RAM, ROM, buttons and LEDs |
| `cpu65c02.sv` | the processor: all WDC 65C02 instructions, decimal mode, interrupts; not cycle exact. Passes Klaus Dormann's 6502 functional test and 65C02 extended opcode test |
| `tms9918.sv` | the video processor: Graphics I and II, 32 sprites (four on a line), flags and interrupt; no text or multicolor mode |
| `program.a` | the program, for the ACME assembler |
| `program.hex` | the assembled ROM, read by the design |

After changing `program.a` run `sh assemble.sh`, then build the project again.

## Memory map

| Address | |
|---|---|
| `$0000-$3FFF` | RAM |
| `$8000` | video processor, data port |
| `$8001` | video processor, control port |
| `$8010` | buttons: left, right, up, down, fire (bits 0 to 4) |
| `$8020` | LEDs |
| `$E000-$FFFF` | ROM |

## Differences from the hardware

- The picture is 640x480 from a 12.5 MHz clock (each clock two pixels wide), with the 256x192
  image of the chip doubled and framed in the backdrop color.
- The video memory is read through several ports at once and the processor's memory answers in
  the same cycle. Both simulate well; for an FPGA they would need adapting to block RAM.
- The project builds the computer as one library (`"fused": ["computer"]`), which simulates
  about 1.5 times faster than separate modules.
