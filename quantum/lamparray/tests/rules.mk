lamparray_common_DEFS := \
	-DMATRIX_ROWS=1 \
	-DMATRIX_COLS=1 \
	-DNO_DEBUG \
	-DIGNORE_ATOMIC_BLOCK \
	-DLAMPARRAY_ENABLE \
	-DLAMPARRAY_LAMP_COUNT=16 \
	-DLAMPARRAY_WIDTH=160000 \
	-DLAMPARRAY_HEIGHT=40000 \
	-DLAMPARRAY_RED_LEVELS=255 \
	-DLAMPARRAY_GREEN_LEVELS=255 \
	-DLAMPARRAY_BLUE_LEVELS=255 \
	-DLAMPARRAY_INTENSITY_LEVELS=1 \
	-DLAMPARRAY_UPDATE_INTERVAL=10000 \
	-DLAMPARRAY_REQUEST_QUEUE_SIZE=4
lamparray_common_SRC := \
	$(QUANTUM_PATH)/lamparray/lamparray.c \
	$(QUANTUM_PATH)/lamparray/tests/lamparray_tests.cpp \
	$(QUANTUM_PATH)/bitwise.c \
	$(PLATFORM_PATH)/timer.c \
	$(PLATFORM_PATH)/$(PLATFORM_KEY)/timer.c
lamparray_common_INC := \
	$(QUANTUM_PATH)/lamparray \
	$(TMK_PATH)/protocol

lamparray_DEFS := $(lamparray_common_DEFS)
lamparray_SRC := $(lamparray_common_SRC)
lamparray_INC := $(lamparray_common_INC)

lamparray_host_timeout_DEFS := $(lamparray_common_DEFS) -DLAMPARRAY_HOST_TIMEOUT_MS=1000
lamparray_host_timeout_SRC := $(lamparray_common_SRC)
lamparray_host_timeout_INC := $(lamparray_common_INC)
