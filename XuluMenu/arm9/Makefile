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
BUILD		:= build
SOURCES := source source/native libfat-mirror
INCLUDES	:= include
DATA		:= ../data
GRAPHICS	:= gfx

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH := -mthumb -mthumb-interwork -march=armv5te -mtune=arm946e-s

CFLAGS   := -g -Wall -Os -ffunction-sections -fdata-sections \
            $(ARCH) $(INCLUDE) -DARM9 -D_NO_BOOTSTUB_
ifeq ($(BANK_CHECK),1)
CFLAGS += -DXULU_BANK_CHECK
endif
ifneq ($(ROLE),)
CFLAGS += -DXULU_$(ROLE)
endif
ifeq ($(TARGET),xulumenu-twl)
CFLAGS += -DXULU_APFIX
ifneq ($(BANK_CHECK),1)
CFLAGS += -DXULU_IRAI_MENU -DXULU_IRAI_PREVIEW -DXULU_IRAI_WRITE
endif
endif
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions
ASFLAGS  := -g $(ARCH)
LDFLAGS   = -specs=ds_arm9.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
ifneq ($(ROLE),)
LDFLAGS += -Wl,--gc-sections
endif
ifeq ($(TWL_BUILD),1)
SOURCES += source/slot1
CFLAGS += -DXULU_STANDALONE_TWL
else
LDFLAGS  += -Wl,--defsym,__secure_area__=0 -Wl,--section-start,.crt0=0x02000000
endif

#---------------------------------------------------------------------------------
# any extra libraries we wish to link with the project
#---------------------------------------------------------------------------------
LIBS := -lfat -lnds9 -lz

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level containing
# include and lib
#---------------------------------------------------------------------------------
LIBDIRS := $(LIBNDS) $(PORTLIBS) $(DEVKITPRO)/portlibs/nds
# LIBDIRS32	:=	$(CURDIR)/../libraries/libnds32

#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add additional
# rules for different file extensions
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export ARM9ELF := $(CURDIR)/$(TARGET).elf
export NRIO_DRIVER := $(CURDIR)/nrio-driver

export VPATH := $(CURDIR)/audio $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))\
                $(foreach dir,$(DATA),$(CURDIR)/$(dir))\
                $(foreach dir,$(GRAPHICS),$(CURDIR)/$(dir))

export DEPSDIR := $(CURDIR)/$(BUILD)

CFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
PNGFILES := $(foreach dir,$(GRAPHICS),$(notdir $(wildcard $(dir)/*.png)))
ifeq ($(ROLE),BRIDGE)
# The bridge uses the text console only, without browser artwork or audio.
PNGFILES :=
CPPFILES := $(filter-out args.cpp file_browse.cpp iconTitle.cpp,$(CPPFILES))
CFILES := $(filter-out menu-audio.c launch-spinner.c,$(CFILES))
BINFILES := load.bin udiskloader.bin recovery_udisk.bin recovery_stage2.bin recovery_nriousb.bin
else
CFILES := $(filter-out nrio_detect.itcm.c,$(CFILES))
BINFILES := menu_dsi.bin load.bin
ifeq ($(ROLE),MENU)
BINFILES += dual.bin arengine.bin arload.bin twlarengine.bin
endif
endif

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

export OFILES_NRIO := $(patsubst nrio-driver/%.c,nrio/%.o,\
                      $(wildcard nrio-driver/card/*.c nrio-driver/dldi/*.c \
                                 nrio-driver/ftl/*.c nrio-driver/nand/*.c))
export OFILES := $(PNGFILES:.png=.o) $(OFILES_BIN) $(OFILES_SOURCES) $(OFILES_NRIO)

export HFILES := $(PNGFILES:.png=.h) $(addsuffix .h,$(subst .,_,$(BINFILES)))

export INCLUDE  := $(foreach dir,$(INCLUDES),-iquote $(CURDIR)/$(dir))\
                   $(foreach dir,$(LIBDIRS),-I$(dir)/include)\
                   -I$(CURDIR)/$(BUILD)

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)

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
$(ARM9ELF) : $(OFILES) ../Makefile
	@echo linking $(notdir $@)
	@$(LD)  $(LDFLAGS) -Wl,-T,../nrio-driver/tcm-check.ld $(OFILES) $(LIBPATHS) $(LIBS) -o $@

#---------------------------------------------------------------------------------
# bin2o regenerates the size headers alongside the linked objects.
nds_loader_arm9.o: $(OFILES_BIN)

nrio/%.o: $(NRIO_DRIVER)/%.c ../Makefile
	@mkdir -p "$(@D)"
	@echo "NRIO $<"
	@$(CC) $(CFLAGS) -ffreestanding -ffunction-sections -MMD -MP -MF "$(@:.o=.d)" -c "$<" -o "$@"

-include $(OFILES_NRIO:.o=.d)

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
%.s %.h: %.png %.grit
#---------------------------------------------------------------------------------
	grit $< -fts -o$*

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------
