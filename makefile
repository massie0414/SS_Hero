# build.ps1 copies the engine sources to .build so that the SDK folder stays untouched.
JO_ROOT ?= C:/joengine
JO_ENGINE_SRC_DIR = .build/jo_engine
COMPILER_DIR = $(JO_ROOT)/Compiler

JO_MINIMAL = 1
JO_COMPILE_WITH_PRINTF_MODULE = 1
JO_COMPILE_WITH_3D_MODULE = 1
JO_COMPILE_WITH_PROFILER_MODULE = 1
JO_DEBUG = 1
JO_NTSC = 1
JO_FRAMERATE = 2
JO_MAX_SPRITE = 32
JO_GLOBAL_MEMORY_SIZE_FOR_MALLOC = 65536
JO_GAME_TITLE = CAPE PHYSICS SAMPLE
JO_GAME_RELEASE_DATE = 20261226
JO_GAME_VERSION = V1.000
JO_CD_SECTOR_SIZE = 2352
SRCS = src/main.c src/render.c src/cape.c src/anim.c src/fx.c src/hero_data.c

include $(COMPILER_DIR)/COMMON/jo_engine_makefile
