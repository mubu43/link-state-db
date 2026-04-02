# ============================================================================
# LSDB Engine - Makefile
# High-Performance Link-State Database Engine
# ============================================================================

CC       = gcc
CFLAGS   = -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L \
           -Iinclude -O2 -g
LDFLAGS  = -pthread -lm

# Directories
SRC_DIR  = src
INC_DIR  = include
TEST_DIR = tests
BUILD_DIR = build
BIN_DIR  = $(BUILD_DIR)/bin
OBJ_DIR  = $(BUILD_DIR)/obj
TEST_BIN_DIR = $(BUILD_DIR)/tests

# Source files
SRCS     = $(SRC_DIR)/log.c \
           $(SRC_DIR)/rbtree.c \
           $(SRC_DIR)/pqueue.c \
           $(SRC_DIR)/lsa.c \
           $(SRC_DIR)/lsdb.c \
           $(SRC_DIR)/route_table.c \
           $(SRC_DIR)/route_policy.c \
           $(SRC_DIR)/spf.c \
           $(SRC_DIR)/engine.c \
           $(SRC_DIR)/main.c

# Object files
OBJS     = $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/%.o,$(SRCS))
LIB_OBJS = $(filter-out $(OBJ_DIR)/main.o,$(OBJS))

# Target binary
TARGET   = $(BIN_DIR)/lsdb-engine

# Test files
TEST_SRCS    = $(wildcard $(TEST_DIR)/*.c)
TEST_TARGETS = $(patsubst $(TEST_DIR)/%.c,$(TEST_BIN_DIR)/%,$(TEST_SRCS))

# ============================================================================
# Main targets
# ============================================================================

.PHONY: all clean test run demo help

all: $(TARGET)

$(TARGET): $(OBJS) | $(BIN_DIR)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)
	@echo ""
	@echo "Build successful: $@"
	@echo "Run: $@ --demo"

# ============================================================================
# Object compilation
# ============================================================================

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

# ============================================================================
# Test targets
# ============================================================================

test: $(TEST_TARGETS)
	@echo ""
	@echo "=== Running All Tests ==="
	@echo ""
	@for t in $(TEST_TARGETS); do \
		echo "--- Running $$t ---"; \
		$$t || exit 1; \
	done
	@echo ""
	@echo "=== All Tests Passed ==="

$(TEST_BIN_DIR)/test_rbtree: $(TEST_DIR)/test_rbtree.c $(OBJ_DIR)/rbtree.o | $(TEST_BIN_DIR)
	$(CC) $(CFLAGS) $< $(OBJ_DIR)/rbtree.o -o $@ $(LDFLAGS)

$(TEST_BIN_DIR)/test_lsdb: $(TEST_DIR)/test_lsdb.c $(LIB_OBJS) | $(TEST_BIN_DIR)
	$(CC) $(CFLAGS) $< $(LIB_OBJS) -o $@ $(LDFLAGS)

$(TEST_BIN_DIR)/test_spf: $(TEST_DIR)/test_spf.c $(LIB_OBJS) | $(TEST_BIN_DIR)
	$(CC) $(CFLAGS) $< $(LIB_OBJS) -o $@ $(LDFLAGS)

$(TEST_BIN_DIR)/test_route_policy: $(TEST_DIR)/test_route_policy.c $(LIB_OBJS) | $(TEST_BIN_DIR)
	$(CC) $(CFLAGS) $< $(LIB_OBJS) -o $@ $(LDFLAGS)

# ============================================================================
# Convenience targets
# ============================================================================

run: $(TARGET)
	$(TARGET)

demo: $(TARGET)
	$(TARGET) --demo

debug: CFLAGS += -DDEBUG -fsanitize=address -fsanitize=undefined
debug: LDFLAGS += -fsanitize=address -fsanitize=undefined
debug: clean all

# ============================================================================
# Directory creation
# ============================================================================

$(BIN_DIR) $(OBJ_DIR) $(TEST_BIN_DIR):
	mkdir -p $@

# ============================================================================
# Clean
# ============================================================================

clean:
	rm -rf $(BUILD_DIR)
	@echo "Clean complete."

# ============================================================================
# Help
# ============================================================================

help:
	@echo ""
	@echo "LSDB Engine Build System"
	@echo "========================"
	@echo ""
	@echo "  make             - Build the engine"
	@echo "  make test        - Build and run all unit tests"
	@echo "  make run         - Build and run the engine (interactive)"
	@echo "  make demo        - Build and run with demo topology"
	@echo "  make debug       - Build with AddressSanitizer enabled"
	@echo "  make clean       - Remove build artifacts"
	@echo "  make help        - Show this help"
	@echo ""
