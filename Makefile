# macOS build helper for SubtitleGeneratorAI.
#
#     make deps      # brew install cmake ninja qt ffmpeg
#     make           # fetch transcribe.cpp, configure and build
#     make run
#     make app       # a .app bundle with Qt inside, for other Macs of this CPU type
#     make test      # build and run the unit tests (no model necessary)
#     make test-pipeline  # real jobs with the downloaded models (slow)
#
# Builds natively for the machine's CPU even when invoked from a Rosetta
# terminal, so Apple Silicon gets an arm64 binary with Metal acceleration.
# Linux and Windows builds use CMake directly (see README.md).

ifneq ($(shell uname -s),Darwin)
$(error This Makefile is for macOS only; see README.md for Linux/Windows)
endif

# Apple Silicon reports hw.optional.arm64=1 even under Rosetta, unlike uname -m.
ifeq ($(shell sysctl -n hw.optional.arm64 2>/dev/null),1)
ARCH ?= arm64
else
ARCH ?= x86_64
endif

ifeq ($(ARCH),arm64)
BREW ?= /opt/homebrew/bin/brew
else
BREW ?= /usr/local/bin/brew
endif

BUILD_DIR  ?= build
BUILD_TYPE ?= Release
JOBS       ?= $(shell sysctl -n hw.ncpu)

TRANSCRIBE_DIR    := third_party/transcribe.cpp
TRANSCRIBE_REPO   := https://github.com/handy-computer/transcribe.cpp.git
# transcribe.cpp v0.6.0. Must match the gitlink recorded in the repo
# (git ls-tree HEAD third_party/)
TRANSCRIBE_COMMIT := fcdf11ce393741db1bf7a84c9d3b6d74c6684866

BREW_PREFIX := $(shell $(BREW) --prefix 2>/dev/null)
QT_PREFIX   := $(shell $(BREW) --prefix qt 2>/dev/null)

# Run every tool under the target arch with Homebrew first on PATH, so a
# Rosetta shell or an active conda env (which ships Qt 5) can't leak in.
ENV   := env PATH="$(BREW_PREFIX)/bin:/usr/bin:/bin:/usr/sbin:/sbin"
RUN   := arch -$(ARCH) $(ENV)
CMAKE := $(RUN) $(BREW_PREFIX)/bin/cmake

APP := $(BUILD_DIR)/bin/SubtitleGeneratorAI

# `make app` uses its own build folder, so it does not change the build that
# `make` and `make run` use.
APP_BUILD_DIR ?= build-app
APP_BUNDLE    := $(APP_BUILD_DIR)/bin/SubtitleGeneratorAI.app

.PHONY: all help deps transcribe configure build app test test-pipeline run doctor clean distclean

all: build

help:
	@echo "Targets:"
	@echo "  deps       Install cmake, ninja, qt and ffmpeg via Homebrew ($(BREW))"
	@echo "  transcribe Fetch transcribe.cpp @ $(TRANSCRIBE_COMMIT) into $(TRANSCRIBE_DIR)"
	@echo "  configure  Run CMake ($(BUILD_TYPE), $(ARCH)) into $(BUILD_DIR)/"
	@echo "  build      Build the app (default target)"
	@echo "  app        Build $(APP_BUNDLE) with the Qt frameworks inside"
	@echo "  test       Build and run the unit tests"
	@echo "  test-pipeline  Run real jobs with the models in $(MODELS_DIR)"
	@echo "  run        Build and launch the app"
	@echo "  doctor     Show the detected toolchain"
	@echo "  clean      Remove $(BUILD_DIR)/"
	@echo "  distclean  Also remove the fetched transcribe.cpp sources"
	@echo "Variables: ARCH=$(ARCH) BUILD_TYPE=$(BUILD_TYPE) BUILD_DIR=$(BUILD_DIR) JOBS=$(JOBS)"

deps:
	@test -x "$(BREW)" || { echo "Homebrew not found at $(BREW)." \
	  "Install it from https://brew.sh (natively, not under Rosetta)."; exit 1; }
	arch -$(ARCH) $(BREW) install cmake ninja qt ffmpeg

transcribe: $(TRANSCRIBE_DIR)/CMakeLists.txt

# Pull the pinned commit directly. This works also in a copy of the repo
# that has no submodule configuration (`git submodule update --init` also
# works, with .gitmodules).
$(TRANSCRIBE_DIR)/CMakeLists.txt:
	rm -rf $(TRANSCRIBE_DIR)
	git init -q $(TRANSCRIBE_DIR)
	git -C $(TRANSCRIBE_DIR) remote add origin $(TRANSCRIBE_REPO)
	git -C $(TRANSCRIBE_DIR) fetch --depth 1 origin $(TRANSCRIBE_COMMIT)
	git -C $(TRANSCRIBE_DIR) checkout -q FETCH_HEAD

configure: $(BUILD_DIR)/build.ninja

$(BUILD_DIR)/build.ninja: CMakeLists.txt $(TRANSCRIBE_DIR)/CMakeLists.txt
	@test -n "$(QT_PREFIX)" -a -d "$(QT_PREFIX)" || { echo "Qt 6 not found; run 'make deps'."; exit 1; }
	$(CMAKE) -S . -B $(BUILD_DIR) -G Ninja \
	  -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) \
	  -DCMAKE_OSX_ARCHITECTURES=$(ARCH) \
	  -DCMAKE_PREFIX_PATH="$(QT_PREFIX)" \
	  -DCMAKE_IGNORE_PREFIX_PATH=/opt/anaconda3
	@touch $@

build: configure
	$(CMAKE) --build $(BUILD_DIR) -j $(JOBS)
	@echo "Built $(APP) ($$(lipo -archs $(APP)))"

# A .app bundle for this CPU type (ARCH). macdeployqt copies the Qt frameworks
# and the libraries they need into the bundle, so the app needs no Homebrew Qt.
# GGML_NATIVE=OFF compiles ggml without -march=native, so the app also runs on
# older CPUs of the same type. ffmpeg is not in the bundle: the app looks for
# it in /opt/homebrew/bin, /usr/local/bin and /usr/bin.
app: $(TRANSCRIBE_DIR)/CMakeLists.txt
	@test -n "$(QT_PREFIX)" -a -d "$(QT_PREFIX)" || { echo "Qt 6 not found; run 'make deps'."; exit 1; }
	$(CMAKE) -S . -B $(APP_BUILD_DIR) -G Ninja \
	  -DCMAKE_BUILD_TYPE=Release \
	  -DCMAKE_OSX_ARCHITECTURES=$(ARCH) \
	  -DCMAKE_PREFIX_PATH="$(QT_PREFIX)" \
	  -DCMAKE_IGNORE_PREFIX_PATH=/opt/anaconda3 \
	  -DCMAKE_MACOSX_BUNDLE=ON \
	  -DGGML_NATIVE=OFF \
	  -DBUILD_SHARED_LIBS=OFF \
	  -DSGA_BUILD_TESTS=OFF
	$(CMAKE) --build $(APP_BUILD_DIR) -j $(JOBS) --target SubtitleGeneratorAI
	$(RUN) $(QT_PREFIX)/bin/macdeployqt $(APP_BUNDLE) -always-overwrite
	# macdeployqt changes libraries after they are signed. On Apple Silicon the
	# system kills an app with an invalid signature, so sign it again (ad-hoc).
	codesign --force --deep --sign - $(APP_BUNDLE)
	codesign --verify --deep --strict $(APP_BUNDLE)
	@echo "Built $(APP_BUNDLE) ($$(lipo -archs $(APP_BUNDLE)/Contents/MacOS/SubtitleGeneratorAI))"

UNIT_TESTS := tst_cuebuilder tst_audiopieces tst_layout tst_jobqueue tst_translation tst_settings tst_progresspanel
MODELS_DIR ?= $(HOME)/Library/Application Support/SubtitleGeneratorAI/models
TEST_AUDIO := $(BUILD_DIR)/tests/speech.aiff

test: configure
	$(CMAKE) --build $(BUILD_DIR) -j $(JOBS) --target $(UNIT_TESTS)
	$(RUN) $(BREW_PREFIX)/bin/ctest --test-dir $(BUILD_DIR) -L unit --output-on-failure

# CI makes the audio with espeak-ng. Here the macOS 'say' command makes it.
test-pipeline: configure
	$(CMAKE) --build $(BUILD_DIR) -j $(JOBS) --target tst_pipeline
	say -f tests/data/speech.txt -o $(TEST_AUDIO)
	SGA_TEST_MODEL_DIR="$(MODELS_DIR)" SGA_TEST_AUDIO="$(CURDIR)/$(TEST_AUDIO)" \
	  $(RUN) $(BREW_PREFIX)/bin/ctest --test-dir $(BUILD_DIR) -L pipeline --output-on-failure

run: build
	$(RUN) ./$(APP)

doctor:
	@echo "ARCH        $(ARCH) (shell translated by Rosetta: $$(sysctl -n sysctl.proc_translated 2>/dev/null || echo 0))"
	@echo "brew        $(BREW) -> $(or $(BREW_PREFIX),MISSING)"
	@echo "cmake       $$(test -x $(BREW_PREFIX)/bin/cmake && $(BREW_PREFIX)/bin/cmake --version | head -1 || echo MISSING)"
	@echo "ninja       $$(test -x $(BREW_PREFIX)/bin/ninja && $(BREW_PREFIX)/bin/ninja --version || echo MISSING)"
	@echo "qt          $$(test -d '$(QT_PREFIX)' && echo $(QT_PREFIX) || echo MISSING)"
	@echo "ffmpeg      $$(test -x $(BREW_PREFIX)/bin/ffmpeg && echo $(BREW_PREFIX)/bin/ffmpeg || echo MISSING)"
	@echo "transcribe  $$(test -f $(TRANSCRIBE_DIR)/CMakeLists.txt && git -C $(TRANSCRIBE_DIR) rev-parse --short HEAD || echo 'not fetched')"

clean:
	rm -rf $(BUILD_DIR)

distclean: clean
	rm -rf $(TRANSCRIBE_DIR)
	mkdir -p $(TRANSCRIBE_DIR)
