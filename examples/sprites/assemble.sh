#!/bin/sh
# Assembles program.a into program.hex, which the ROM of the design reads.
set -e
cd "$(dirname "$0")"
acme program.a
od -An -v -tx1 program.bin > program.hex
rm program.bin
echo "program.hex written"
