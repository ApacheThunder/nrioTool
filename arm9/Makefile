#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------
ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

include $(DEVKITARM)/ds_rules

#---------------------------------------------------------------------------------
# BUILD is the directory where object files & intermediate files will be placed
# SOURCES is a list of directories containing source code
# INCLUDES is a list of directories containing extra header files
# DATA is a list of directories containing binary files embedded using bin2o
# GRAPHICS is a list of directories containing image files to be converted with grit
# all directories are relative to this makefile
#---------------------------------------------------------------------------------
BUILD    := build
FEATURE_SOURCES := source source/file-browser source/dump-cart source/diagnostics \
                   source/recovery source/dldi-menu source/udisk/menu \
                   source/cart source/common/assets source/ui
CORE_SOURCES := source/common source/recovery_nand source/udisk
SOURCES  := $(FEATURE_SOURCES) $(CORE_SOURCES)
INCLUDES := include source source/common
DATA     := ../data
GRAPHICS := graphics

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH	:= 	-mthumb -mthumb-interwork -march=armv5te -mtune=arm946e-s

CFLAGS  :=	-g -Wall -Os \
            $(ARCH) $(INCLUDE) -DARM9 -D_NO_BOOTSTUB_
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions
ASFLAGS  := -g $(ARCH)
LDFLAGS   = -specs=ds_arm9.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

#---------------------------------------------------------------------------------
# any extra libraries we wish to link with the project
#---------------------------------------------------------------------------------
LIBS := -lfat -lnds9 -lz

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level containing
# include and lib
#---------------------------------------------------------------------------------
LIBDIRS		:= $(LIBNDS) $(PORTLIBS)

#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add additional
# rules for different file extensions
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export ARM9ELF := $(CURDIR)/$(TARGET).elf
export XULU_NATIVE := $(CURDIR)/../XuluMenu/arm9/source/native
export NRIO_DRIVER := $(CURDIR)/nrio-driver

export VPATH := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
                $(foreach dir,$(DATA),$(CURDIR)/$(dir)) \
				$(foreach dir,$(GRAPHICS),$(CURDIR)/$(dir))

export DEPSDIR := $(CURDIR)/$(BUILD)

# Preserve the original link order after moving the former top-level sources.
source_files = $(foreach dir,$(1),$(notdir $(wildcard $(dir)/*.$(2))))
ordered_sources = $(sort $(call source_files,$(FEATURE_SOURCES),$(1))) $(call source_files,$(CORE_SOURCES),$(1))
CFILES   := $(call ordered_sources,c)
CPPFILES := $(call ordered_sources,cpp)
SFILES   := $(call ordered_sources,s)
BMPFILES := $(foreach dir,$(GRAPHICS),$(notdir $(wildcard $(dir)/*.bmp)))
BINFILES := $(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ projects, CC for standard C
#---------------------------------------------------------------------------------
ifeq ($(strip $(CPPFILES)),)
#---------------------------------------------------------------------------------
  export LD := $(CC)
#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------
  export LD := $(CXX)
#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------

export OFILES_BIN   :=	$(addsuffix .o,$(BINFILES))

export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)

export OFILES_NRIO := $(patsubst nrio-driver/%.c,nrio/%.itcm.o,\
                      $(wildcard nrio-driver/card/*.c nrio-driver/dldi/*.c \
                                 nrio-driver/ftl/*.c nrio-driver/nand/*.c))
export OFILES := snapshot-banked.o snapshot-save-record.o snapshot-bank-patch.o $(BMPFILES:.bmp=.o) $(OFILES_BIN) $(OFILES_SOURCES) $(OFILES_NRIO)

export HFILES := $(BMPFILES:.bmp=.h) $(addsuffix .h,$(subst .,_,$(BINFILES)))

export INCLUDE  := $(foreach dir,$(INCLUDES),-iquote $(CURDIR)/$(dir))\
                   $(foreach dir,$(LIBDIRS),-I$(dir)/include)\
                   -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

.PHONY: $(BUILD) clean

#---------------------------------------------------------------------------------
$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).elf


#---------------------------------------------------------------------------------
else

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
$(ARM9ELF) : $(OFILES) ../nrio-driver/tcm-check.ld
	@echo linking $(notdir $@)
	@$(LD)  $(LDFLAGS) -Wl,-T,../nrio-driver/tcm-check.ld $(OFILES) $(LIBPATHS) $(LIBS) -o $@

#---------------------------------------------------------------------------------
# Present reports at input/frame boundaries in front-end code only. Keep
# libnds, ITCM card operations, the NAND driver and loaders independent.
UI_FRAME_FLAGS := -DswiWaitForVBlank=nrioUiWait -DscanKeys=nrioUiScan
main.o xulu-settings.o: CXXFLAGS += $(UI_FRAME_FLAGS)
bank-menu.o boot-report.o c1-diagnostics.o nand-capacity-ui.o nand-health-ui.o \
snapshot-menu.o rom-dump-ui.o file-browser.o name-editor.o sd-recovery.o \
udisk-setup.o: CFLAGS += $(UI_FRAME_FLAGS)

# Always rebuild the three setup objects across inspection / writer switches.
# Keep the single-purpose builds for hardware qualification. Normal
# builds choose one reviewed operation from the actual registration.
.PHONY: bank-mode
bank-menu.o bank-files.o bank-setup.o: bank-mode
ifeq ($(BANK_WRITE),1)
# Provisioning only.
else ifeq ($(BANK_REPLACE),0)
bank-menu.o bank-files.o bank-setup.o: CFLAGS += -DNRIO_BANK_INSPECT_ONLY
else ifeq ($(BANK_REPLACE),1)
bank-menu.o bank-files.o bank-setup.o: CFLAGS += -DNRIO_BANK_REPLACE
else
bank-menu.o bank-files.o bank-setup.o: CFLAGS += -DNRIO_BANK_REPLACE -DNRIO_BANK_SETUP
endif

# Reuse the menu's journal, bank ECC and overlay checks on the guarded cart mount.
finish-save.o: CFLAGS += -ffunction-sections
snapshot-%.o: $(XULU_NATIVE)/%.c ../Makefile
	@$(CC) $(CFLAGS) -DXULU_BRIDGE -DXULU_BANK_ROOT='"cart:/dsystem/"' -ffunction-sections -MMD -MP -MF "$(@:.o=.d)" -c "$<" -o "$@"

# devkitARM places code from *.itcm.o in ARM9 ITCM. Keep ARM mode for
# the two bus hot paths, as in the standalone BlocksDS driver.
nrio/card/bus.itcm.o nrio/card/fifo.itcm.o: NRIO_MODE := -marm
nrio/%.itcm.o: $(NRIO_DRIVER)/%.c ../Makefile
	@mkdir -p "$(@D)"
	@echo "NRIO $<"
	@$(CC) $(CFLAGS) $(NRIO_MODE) -ffreestanding -ffunction-sections -MMD -MP -MF "$(@:.o=.d)" -c "$<" -o "$@"

%.bin.o %_bin.h : %.bin
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@$(bin2o)

#---------------------------------------------------------------------------------
# This rule creates assembly source files using grit
# grit takes an image file and a .grit describing how the file is to be processed
# add additional rules like this for each image extension
# you use in the graphics folders
#---------------------------------------------------------------------------------
%.s %.h: %.bmp %.grit
#---------------------------------------------------------------------------------
	grit $< -fts -o$*

-include $(DEPSDIR)/*.d
-include $(OFILES_NRIO:.o=.d)

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------

