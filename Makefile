# Makefile for Magi System CLI

# Compiler settings
CXX      := g++
CXXFLAGS := -Wall -Wextra -std=c++17 -I include

# Directories
SRC_DIR     := src
OBJ_DIR     := build
BIN_DIR     := bin
INCLUDE_DIR := include

# Target executable
TARGET := $(BIN_DIR)/magi_system

# 1. Recursive Source Finding
# Secara otomatis mencari semua file .cpp di dalam src/ dan semua sub-foldernya
SRCS := $(filter-out $(SRC_DIR)/test_packet.cpp, $(shell find $(SRC_DIR) -name '*.cpp'))

# 2. Dynamic Object Mapping
# Mengubah path src/xxx/yyy.cpp menjadi build/xxx/yyy.o
OBJS := $(patsubst $(SRC_DIR)/%.cpp,$(OBJ_DIR)/%.o,$(SRCS))

# Main targets
all: directories $(TARGET)

# Create necessary root directories
directories:
	@mkdir -p $(OBJ_DIR) $(BIN_DIR) $(OBJ_DIR)/test/core

# Link object files to create executable
$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) $^ -o $@
	@echo "Build successful! Executable is at $(TARGET)"

# Compile source files into object files
$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# Run the CLI simulator
run: all
	./$(TARGET)

# Clean up generated files
clean:
	rm -rf $(OBJ_DIR) $(TARGET)
	@echo "Cleaned up $(OBJ_DIR) and $(TARGET)"

# Rebuild everything from scratch
rebuild: clean all

.PHONY: all clean rebuild run directories

# Untuk test
TEST_BIN  := $(BIN_DIR)/test_packet
TEST_SRCS := $(filter-out $(SRC_DIR)/main.cpp, $(shell find $(SRC_DIR) -name '*.cpp'))
TEST_OBJS := $(patsubst $(SRC_DIR)/%.cpp,$(OBJ_DIR)/test/%.o,$(TEST_SRCS))

$(OBJ_DIR)/test/%.o: $(SRC_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(TEST_BIN): $(TEST_OBJS)
	$(CXX) $(CXXFLAGS) $^ -o $@

test: directories $(TEST_BIN)
	./$(TEST_BIN)

.PHONY: all clean rebuild run directories test