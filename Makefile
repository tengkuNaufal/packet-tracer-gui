# Makefile for Magi System CLI

# Compiler settings
CXX      := g++
CXXFLAGS := -Wall -Wextra -std=c++17 -I include

# Platform settings
ifeq ($(OS),Windows_NT)
	PLATFORM := windows
	EXE_EXT  := .exe
	MKDIR    = powershell -NoProfile -Command "New-Item -ItemType Directory -Force -Path '$(subst /,\,$1)' | Out-Null"
	RM       = powershell -NoProfile -Command "if (Test-Path -LiteralPath '$(subst /,\,$1)') { Remove-Item -LiteralPath '$(subst /,\,$1)' -Recurse -Force }"
	RUN_CMD  = .\$(subst /,\,$(TARGET))
else
	PLATFORM := linux
	EXE_EXT  :=
	MKDIR    = mkdir -p "$1"
	RM       = rm -rf "$1"
	RUN_CMD  = ./$(TARGET)
endif

# Directories
SRC_DIR     := src
BUILD_ROOT  := build
BIN_ROOT    := bin
OBJ_DIR     := $(BUILD_ROOT)/$(PLATFORM)
BIN_DIR     := $(BIN_ROOT)/$(PLATFORM)

# Target executable
TARGET := $(BIN_DIR)/magi_system$(EXE_EXT)

# 1. Recursive Source Finding (portable: Windows/Linux)
# Secara otomatis mencari semua file .cpp di dalam src/ dan semua sub-foldernya
rwildcard = $(foreach d,$(wildcard $1*),$(call rwildcard,$d/,$2) $(filter $(subst *,%,$2),$d))
SRCS := $(call rwildcard,$(SRC_DIR)/,*.cpp)

# 2. Dynamic Object Mapping
# Mengubah path src/xxx/yyy.cpp menjadi build/<platform>/xxx/yyy.o
OBJS := $(patsubst $(SRC_DIR)/%.cpp,$(OBJ_DIR)/%.o,$(SRCS))

# Main targets
all: directories $(TARGET)

# Create necessary root directories
directories:
	@$(call MKDIR,$(OBJ_DIR))
	@$(call MKDIR,$(BIN_DIR))

# Link object files to create executable
$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) $^ -o $@
	@echo "Build successful! Executable is at $(TARGET)"

# Compile source files into object files
$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp
	@$(call MKDIR,$(@D))
	$(CXX) $(CXXFLAGS) -c $< -o $@

# Run the CLI simulator
run: all
	$(RUN_CMD)

# Clean up generated files
clean:
	@$(call RM,$(OBJ_DIR))
	@$(call RM,$(TARGET))
	@echo "Cleaned up $(OBJ_DIR) and $(TARGET)"

clean-all:
	@$(call RM,$(BUILD_ROOT))
	@$(call RM,$(BIN_ROOT)/windows)
	@$(call RM,$(BIN_ROOT)/linux)
	@echo "Cleaned up all platform build outputs"

# Rebuild everything from scratch
rebuild: clean all

.PHONY: all clean clean-all rebuild run directories
