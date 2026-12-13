#!/usr/bin/env bash
set -e

rm -rf third_party/acpica
git clone --depth 1 https://github.com/open-acpica/acpica.git third_party/acpica
rm -rf third_party/acpica/.git
sed -i '170,171c\#if defined(__mnix__)\n#include <platform/acmnix.h>' third_party/acpica/source/include/platform/acenv.h
