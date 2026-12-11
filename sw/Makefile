# DE10-Lite DOOM software build.  Run from WSL:  make -C sw pc   (use -j2)
# Targets:
#   pc   L1 PC-native: build/l1/doom_pc (real time) and build/l1/doom_pc_det (deterministic ticks)
#   fw   L2 rv32im firmware and flash images -> build/l2/ (see fw.mk; needs riscv-none-elf-gcc in PATH)
# Heavy object files go to $(OBJROOT) (WSL ext4); the deliverables go to build/l1/.

SW_DIR   := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
ROOT     := $(abspath $(SW_DIR)/..)
DG       := $(ROOT)/third_party/doomgeneric
OUT_L1   := $(ROOT)/build/l1
OBJROOT  ?= $(HOME)/build/de10lite_doom/sw

CC       ?= gcc
OPT      ?= -O2
CFLAGS_DG := $(OPT) -w -fwrapv -fno-strict-aliasing -DNORMALUNIX -DLINUX -D_DEFAULT_SOURCE \
             -DCMAP256 -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 -I$(DG)
CFLAGS_PORT := $(OPT) -Wall -Wextra -fwrapv -DCMAP256 -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 \
               -D_DEFAULT_SOURCE -I$(DG) -I$(SW_DIR)port -I$(SW_DIR)third_party -I$(SW_DIR)include

# DOOM engine sources: the doomgeneric upstream list minus the platform file.
DOOM_OBJS := dummy am_map doomdef doomstat dstrings d_event d_items d_iwad d_loop d_main d_mode d_net \
  f_finale f_wipe g_game hu_lib hu_stuff info i_cdmus i_endoom i_joystick i_scale i_sound i_system i_timer \
  memio m_argv m_bbox m_cheat m_config m_controls m_fixed m_menu m_misc m_random p_ceilng p_doors p_enemy \
  p_floor p_inter p_lights p_map p_maputl p_mobj p_plats p_pspr p_saveg p_setup p_sight p_spec p_switch \
  p_telept p_tick p_user r_bsp r_data r_draw r_main r_plane r_segs r_sky r_things sha1 sounds statdump \
  st_lib st_stuff s_sound tables v_video wi_stuff w_checksum w_file w_main w_wad z_zone w_file_stdc \
  i_input i_video doomgeneric

.PHONY: pc clean-pc
.DEFAULT_GOAL := pc
include $(SW_DIR)fw.mk
pc: $(OUT_L1)/doom_pc $(OUT_L1)/doom_pc_det

# $(1)=variant dir name, $(2)=extra port flags
define PC_RULES
DOOM_OBJ_$(1) := $(addprefix $(OBJROOT)/$(1)/doom/,$(addsuffix .o,$(DOOM_OBJS)))
$(OBJROOT)/$(1)/doom/%.o: $(DG)/%.c
	@mkdir -p $$(dir $$@)
	$(CC) $(CFLAGS_DG) -c $$< -o $$@
$(OBJROOT)/$(1)/pc_main.o: $(SW_DIR)port/pc_main.c $(wildcard $(SW_DIR)port/*.h)
	@mkdir -p $$(dir $$@)
	$(CC) $(CFLAGS_PORT) $(2) -c $$< -o $$@
$(OBJROOT)/$(1)/de10_video.o: $(SW_DIR)port/de10_video.c $(wildcard $(SW_DIR)port/*.h)
	@mkdir -p $$(dir $$@)
	$(CC) $(CFLAGS_PORT) $(2) -c $$< -o $$@
endef
$(eval $(call PC_RULES,rt,))
$(eval $(call PC_RULES,det,-DDE10_DETERMINISTIC=1))

$(OUT_L1)/doom_pc: $(DOOM_OBJ_rt) $(OBJROOT)/rt/pc_main.o $(OBJROOT)/rt/de10_video.o
	@mkdir -p $(OUT_L1)
	$(CC) $(OPT) -Wl,--wrap=I_Error $^ -o $@ -lm
$(OUT_L1)/doom_pc_det: $(DOOM_OBJ_det) $(OBJROOT)/det/pc_main.o $(OBJROOT)/det/de10_video.o
	@mkdir -p $(OUT_L1)
	$(CC) $(OPT) -Wl,--wrap=I_Error $^ -o $@ -lm

clean-pc:
	rm -rf $(OBJROOT) $(OUT_L1)/doom_pc $(OUT_L1)/doom_pc_det
