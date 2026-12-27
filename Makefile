NAME = Nebula-Optimizer.exe
.DEFAULT_GOAL := all

SHELL := sh.exe

CXX = g++
WINDRES = windres
WINDRES_CPP := $(shell cygpath -m "$$(command -v gcc)")

CXXFLAGS = -Wall -Wextra -Werror -std=c++17 -MMD -MP \
	-D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A000008 \
	-O2 -D_FORTIFY_SOURCE=2 -fstack-protector-strong -fno-strict-aliasing \
	-Iincludes \
	-Iincludes/ui \
	-Iincludes/json \
	-Iincludes/optimizer

LDFLAGS = -static -static-libgcc -static-libstdc++ \
	-Wl,--dynamicbase,--nxcompat,--high-entropy-va \
	-lwinmm -lpdh -ladvapi32 -lshell32 -lpsapi -lpowrprof -lole32 -loleaut32 \
	-luuid -ltdh -liphlpapi -lws2_32 -lcfgmgr32 -lgdi32

ICON = src/image/icon/other.ico
MANIFEST = nebula_optimizer.manifest
RC_FILE = nebula_optimizer.rc
RC_OBJ = obj/nebula_optimizer_res.o

SRC_DIR = src
OBJ_DIR = obj

SRC = \
	$(wildcard $(SRC_DIR)/*.cpp) \
	$(wildcard $(SRC_DIR)/ui/*.cpp) \
	$(wildcard $(SRC_DIR)/json/*.cpp) \
	$(wildcard $(SRC_DIR)/optimizer/*.cpp)

OBJ = $(patsubst $(SRC_DIR)/%.cpp,$(OBJ_DIR)/%.o,$(SRC))
-include $(OBJ:.o=.d)

all: $(NAME) hash

hash: $(NAME)
	@sha256sum "$(NAME)" > "$(NAME).sha256"

stop-nebula:
	@powershell.exe -NoProfile -Command "\$$items=Get-CimInstance Win32_Process -Filter \"Name='$(NAME)'\" -ErrorAction SilentlyContinue; \$$items | Where-Object { \$$_.CommandLine -notmatch '--watchdog' } | ForEach-Object { Stop-Process -Id \$$_.ProcessId -Force -ErrorAction SilentlyContinue }; \$$limit=(Get-Date).AddSeconds(15); while ((Get-Process -Name ([IO.Path]::GetFileNameWithoutExtension('$(NAME)')) -ErrorAction SilentlyContinue) -and (Get-Date) -lt \$$limit) { Start-Sleep -Milliseconds 100 }"

$(NAME): stop-nebula $(OBJ) $(RC_OBJ) Makefile
	$(CXX) $(CXXFLAGS) $(OBJ) $(RC_OBJ) $(LDFLAGS) -o $(NAME)

$(RC_OBJ): $(RC_FILE) $(ICON) $(MANIFEST)
	@mkdir -p "$(@D)"
	$(WINDRES) --preprocessor="$(WINDRES_CPP) -E -xc -DRC_INVOKED" $(RC_FILE) -O coff -o $(RC_OBJ)

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp
	@mkdir -p "$(@D)"
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	@rm -rf "$(OBJ_DIR)"

fclean: clean
	@rm -f "$(NAME)"

re: fclean all

TEST_OBJ = $(filter-out $(OBJ_DIR)/main.o,$(OBJ))
TEST_EXE = $(patsubst tests/%.cpp,$(OBJ_DIR)/tests/%.exe,$(wildcard tests/*.cpp))
-include $(TEST_EXE:.exe=.d)

$(OBJ_DIR)/tests/%.exe: tests/%.cpp $(TEST_OBJ)
	@mkdir -p "$(@D)"
	$(CXX) $(CXXFLAGS) $< $(TEST_OBJ) $(LDFLAGS) -o $@

# Tests use temporary folders and never apply a Windows setting.
test: $(TEST_EXE)
	@for item in $(TEST_EXE); do "$$item" > /dev/null || { echo "FAILED: $$item"; exit 1; }; echo "ok: $$item"; done

.PHONY: all hash stop-nebula clean fclean re test
