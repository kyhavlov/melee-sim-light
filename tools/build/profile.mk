# Keep game math, stubs, and callers sensitive to cross-unit optimization
# outside GCC's link-time optimizer for both shared and profiled builds.
msl_separate := $(filter $(NATIVE_OBJ_DIR)/gameplay/MSL/% $(NATIVE_OBJ_DIR)/src/stubs/%,$(NATIVE_CORE_OBJS)) \
	$(NATIVE_OBJ_DIR)/src/runtime/math.o $(NATIVE_OBJ_DIR)/src/platform/dolphin_mtx.o \
	$(NATIVE_OBJ_DIR)/gameplay/melee/gr/groldpupupu.o \
	$(NATIVE_OBJ_DIR)/gameplay/melee/ft/ftmaterial.o \
	$(NATIVE_OBJ_DIR)/gameplay/melee/ft/chara/ftKirby/ftkirby.o
$(msl_separate) $(patsubst $(NATIVE_OBJ_DIR)/%,$(PYTHON_OBJ_DIR)/%,$(msl_separate)): override NATIVE_CFLAGS += -fno-lto
$(NATIVE_MAIN_OBJ) $(NATIVE_REPLAY_BENCH_OBJ): override NATIVE_CFLAGS += -fno-lto -fno-profile-use

msl_link := -w -O3 -flto=8 $(RELEASE_ARCH_FLAGS) -ffp-contract=off -fno-strict-aliasing \
	-ffunction-sections -fdata-sections
ifeq ($(MSL_PGO_PHASE),generate)
msl_link += -fprofile-generate=$(MSL_PGO_DIR)
endif
NATIVE_LINK_FLAGS += $(msl_link)
SHARED_LIB_LINK_FLAGS += $(msl_link)
NATIVE_CFLAGS := $(NATIVE_RELEASE_CFLAGS) -flto=8 -fno-ipa-icf -g0 \
	-fno-unroll-loops -fno-peel-loops -fno-tracer -fno-loop-unroll-and-jam \
	-falign-functions=32
ifeq ($(MSL_SHARED_LTO),1)
NATIVE_CFLAGS += -O3 -fno-semantic-interposition
else
NATIVE_CFLAGS += -fprofile-$(MSL_PGO_PHASE)=$(MSL_PGO_DIR) -fprofile-update=single
endif
NATIVE_BASE_CFLAGS := $(NATIVE_CFLAGS)

ifneq ($(MSL_PGO_PHASE),)
.PHONY: msl-profile-generate msl-profile-use
msl-profile-generate: $(NATIVE_BUILD)/train
	@"$<" "$(DATA)"

ifeq ($(MSL_PGO_TARGET),python-pgo)
msl-profile-use: python-shared
$(NATIVE_BUILD)/train: $(ROOT)/tools/build/profile_input.c $(PYTHON_LIBRARY)
	@"$(HOST_CC)" -O2 -I"$(CORE)" $^ -Wl,-rpath,"$(PYTHON_BUILD)" -o "$@"
else
msl-profile-use: native $(NATIVE_REPLAY_BENCH) $(NATIVE_BUILD)/train
$(NATIVE_BUILD)/train: $(ROOT)/tools/build/profile_input.c $(NATIVE_CORE_OBJS)
	@"$(HOST_CC)" -O2 -I"$(CORE)" $(NATIVE_EXE_LINK_FLAGS) $(NATIVE_LINK_FLAGS) $^ $(LDLIBS) -o "$@"
endif
endif
