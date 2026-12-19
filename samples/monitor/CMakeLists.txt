# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.20.0)

# Use this checkout of the library as the sppro module, so the sample builds
# in any west workspace without a manifest entry. A workspace that already
# pins SPPro in its west.yml can delete this line.
list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_SOURCE_DIR}/../..)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(sppro_monitor)

target_sources(app PRIVATE src/main.c)
target_sources_ifdef(CONFIG_CHARACTER_FRAMEBUFFER app PRIVATE src/screen.c)
