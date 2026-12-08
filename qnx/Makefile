# Platoon programs for QNX 8.0 (x86_64). Needs the QNX SDP 8.0 environment:
#
#     (source ~/qnx800/qnxsdp-env.sh && make -C qnx)
#
# The pure C core (../core) is compiled into every program unchanged; it is the same
# code the host tests and the reference simulation build with gcc.
#
# Output: qnx/build/{world,truck,v2vlink,predictor,platoonctl,cpuhog,replytimeout}
QCC     ?= qcc
TARGET  ?= gcc_ntox86_64
CFLAGS  ?= -O2 -g
CFLAGS  += -V$(TARGET) -std=gnu11 -D_QNX_SOURCE -Wall -Wextra -Werror
BUILD   := build

CORE    := ../core/beacon.c ../core/cacc.c ../core/conf.c ../core/ff.c ../core/linkmodel.c \
           ../core/logrow.c ../core/mlp.c ../core/params.c ../core/scenario.c \
           ../core/supervisor.c ../core/truck_core.c ../core/vehicle.c ../core/world_core.c
QCOMMON := common/qutil.c
HDRS    := $(wildcard ../core/*.h common/*.h)
PROGS   := world truck v2vlink predictor platoonctl cpuhog replytimeout

.PHONY: all clean check-env
all: check-env $(addprefix $(BUILD)/,$(PROGS))

check-env:
	@command -v $(QCC) >/dev/null || { echo "qcc not found: source ~/qnx800/qnxsdp-env.sh"; exit 1; }

$(BUILD)/world: world/world.c $(CORE) $(QCOMMON) $(HDRS) | $(BUILD)
	$(QCC) $(CFLAGS) -o $@ world/world.c $(CORE) $(QCOMMON) -lm

$(BUILD)/truck: truck/truck.c $(CORE) $(QCOMMON) $(HDRS) | $(BUILD)
	$(QCC) $(CFLAGS) -o $@ truck/truck.c $(CORE) $(QCOMMON) -lsocket -lm

$(BUILD)/v2vlink: v2vlink/v2vlink.c $(CORE) $(QCOMMON) $(HDRS) | $(BUILD)
	$(QCC) $(CFLAGS) -o $@ v2vlink/v2vlink.c $(CORE) $(QCOMMON) -lsocket -lm

$(BUILD)/predictor: predictor/predictor.c $(CORE) $(QCOMMON) $(HDRS) | $(BUILD)
	$(QCC) $(CFLAGS) -o $@ predictor/predictor.c $(CORE) $(QCOMMON) -lm

$(BUILD)/platoonctl: tools/platoonctl.c $(QCOMMON) $(HDRS) | $(BUILD)
	$(QCC) $(CFLAGS) -o $@ tools/platoonctl.c $(QCOMMON)

$(BUILD)/cpuhog: tools/cpuhog.c $(QCOMMON) $(HDRS) | $(BUILD)
	$(QCC) $(CFLAGS) -o $@ tools/cpuhog.c $(QCOMMON)

$(BUILD)/replytimeout: tools/replytimeout.c | $(BUILD)
	$(QCC) $(CFLAGS) -o $@ tools/replytimeout.c

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
