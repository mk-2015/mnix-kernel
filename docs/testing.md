# How to Test MNIX

- This test assumes you are on a debian-based system with the [following requirements](#requirements)

## Requirements

- QEMU (x86)
- Limine
- A x86 64-bit toolchain
- Makefile
- Any shell
- Xorriso
- OVMF

## Steps

- step 1: Build the kernel, you can follow a guide [here](./compile.md)
- step 2: Run via qemu, `make qemu`

## Debug

- If you want to view debug mode run, `make qemudeb`
