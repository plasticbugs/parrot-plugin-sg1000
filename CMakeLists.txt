# SG-1000: Sega SG-1000 games, drawn by the console's own video chip.
#
#   cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
#   ninja -C build                     -> build/SG1000.CVP
#
# and copy the .CVP into the card's /PLUGINS folder (docs/getting-started.md).
# Made by tools/new-plugin.py.
cmake_minimum_required(VERSION 3.13)
include(cmake/parrotcart.cmake)
project(sg_1000 C CXX ASM)
parrotcart_init()

# The same source makes the same file, whenever and wherever it's built (your
# Mac today, GitHub's release build tomorrow): __DATE__ and __TIME__ come from
# SOURCE_DATE_EPOCH, fixed here (2026-12-27).
set(BUILD_EPOCH 1798329600)
set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})
set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})

add_executable(sg_1000 src/main.c src/sg.c src/screen.c src/lists.c
               ${PARROTCART_DIR}/lib/tms9918/tms.c ${PARROTCART_DIR}/lib/tms9918/mirror.c
               ${PARROTCART_DIR}/lib/ay2sn/ay2sn.c ${PARROTCART_SDK}/sdk/swzip.c)
parrotcart_frames(sg_1000 CONTROLLER2)   # a whole picture every TV frame: the frame kernel,
                                  # reading the console's controller 2 too (cvf_input2)
target_include_directories(sg_1000 PRIVATE src ${PARROTCART_DIR}/lib)
cvfont_use(sg_1000)               # the messages' 6x8 font (screen.c)

# The machine runs every frame: its files at -O3 without -fdata-sections, so
# GCC reaches each file's variables from one base (references/porting.md).
# lib/z80's trace hook stays out of the cart's build.
set_source_files_properties(src/sg.c ${PARROTCART_DIR}/lib/tms9918/tms.c ${PARROTCART_DIR}/lib/tms9918/mirror.c
                            ${PARROTCART_DIR}/lib/ay2sn/ay2sn.c
                            PROPERTIES COMPILE_OPTIONS "-O3;-fno-data-sections")
set_source_files_properties(src/sg.c PROPERTIES COMPILE_DEFINITIONS "Z80_NO_TRACE")

# The features (docs/features.md). Each one links its code, sets up the
# USB port with only what it needs, and puts its flag in the .CVP's USES:
#   PADS KEYBOARD MOUSE MIDI_IN   the USB port as a host, through a powered hub
#   MIDI_OUT                      the USB port as a MIDI device, on a computer
#   MIDI_TIMED                    with MIDI_IN or MIDI_OUT: MIDI sent on time
#   PSRAM                         the 8 MB PSRAM
#   CARD                          the card: files and saves (a plugin with
#                                 OPENS needs it to read its file)
# To add one later, add its word here and its code to src/main.c.
cvcart_features(sg_1000 PADS KEYBOARD CARD)

# The plugin (docs/plugin-rules.md): the ID is yours for good; the version
# is the release's tag without its v.
cvcart_plugin(sg_1000 ID parrotcart.sg1000 NAME "SG-1000" VERSION 0.1.0 BY "Parrot Cart"
              ICON src/icon.txt README CART-README.md FILE SG1000.CVP
              HOME /SG-1000 OPENS .sg .sc .zip FILE_ICON src/file_icon.txt)
