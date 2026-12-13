# Compile

- Compile the kernel

## Install

- Either a gcc built for x86-64bit only or a cross-tool chain compiler.
- Git
- A shell interperter like bash

## Steps

- step 1: clone the repository

```bash
git clone --depth 1 https://github.com/mk-2015/mnix-kernel.git mnix
cd mnix
rm -rf .git
```

- step 2: Download the third party dependincies

```bash
chmod +x deps.sh
./deps.sh
```

- step 3: Compile

```bash
make -j$(nproc)
```

