cmake_minimum_required(VERSION 3.25)
project(SubtitleGeneratorAI VERSION 2.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC OFF)

# GPU acceleration backend for transcribe.cpp/ggml. Vulkan is the recommended
# choice on AMD and Intel: it needs no vendor SDK, and on RDNA/Arc hardware ggml
# picks up cooperative-matrix (tensor core) paths through it. On Apple Silicon,
# transcribe.cpp turns on Metal by itself (TRANSCRIBE_METAL).
set(GPU_BACKEND "none" CACHE STRING
    "GPU backend for transcribe.cpp: none, vulkan, cuda or hip")
set_property(CACHE GPU_BACKEND PROPERTY STRINGS none vulkan cuda hip)

# Superseded by GPU_BACKEND. Kept for backwards-compatibility.
option(WITH_CUDA "Deprecated: use -DGPU_BACKEND=cuda" OFF)

option(SGA_BUILD_TESTS "Build the unit tests (Qt Test)" ON)

string(TOLOWER "${GPU_BACKEND}" _gpu_backend)

if(WITH_CUDA)
    if(_gpu_backend STREQUAL "none")
        message(WARNING "WITH_CUDA is deprecated; prefer -DGPU_BACKEND=cuda")
        set(_gpu_backend "cuda")
    elseif(NOT _gpu_backend STREQUAL "cuda")
        message(FATAL_ERROR
            "WITH_CUDA=ON conflicts with GPU_BACKEND=${GPU_BACKEND}. "
            "Set only GPU_BACKEND.")
    endif()
endif()

# Turn everything off first to reset cached variables when switching backends.
# transcribe.cpp maps TRANSCRIBE_* onto GGML_* itself, so set only these.
set(TRANSCRIBE_VULKAN OFF CACHE BOOL "" FORCE)
set(TRANSCRIBE_CUDA OFF CACHE BOOL "" FORCE)
set(TRANSCRIBE_HIP OFF CACHE BOOL "" FORCE)

if(_gpu_backend STREQUAL "vulkan")
    set(TRANSCRIBE_VULKAN ON CACHE BOOL "" FORCE)
elseif(_gpu_backend STREQUAL "cuda")
    set(TRANSCRIBE_CUDA ON CACHE BOOL "" FORCE)
elseif(_gpu_backend STREQUAL "hip")
    set(TRANSCRIBE_HIP ON CACHE BOOL "" FORCE)
elseif(NOT _gpu_backend STREQUAL "none")
    message(FATAL_ERROR
        "Unknown GPU_BACKEND '${GPU_BACKEND}' (expected none, vulkan, cuda or hip)")
endif()

if(_gpu_backend STREQUAL "none" AND APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    message(STATUS "GPU backend: Metal")
elseif(_gpu_backend STREQUAL "none")
    message(STATUS "GPU backend: none (CPU inference only)")
else()
    message(STATUS "GPU backend: ${_gpu_backend}")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Core Concurrent Network)

set(SOURCES
    src/main.cpp
    src/core/AudioExtractor.cpp
    src/core/FfmpegLocator.cpp
    src/core/TranscriptionEngine.cpp
    src/core/AudioPieces.cpp
    src/core/CueBuilder.cpp
    src/core/MediaProbe.cpp
    src/core/SubtitleLayout.cpp
    src/core/TranslationEngine.cpp
    src/core/LlmTranslator.cpp
    src/core/HttpJson.cpp
    src/core/SubtitleWriter.cpp
    src/core/VideoEmbedder.cpp
    src/pipeline/JobQueue.cpp
    src/pipeline/BatchProcessor.cpp
    src/pipeline/ProcessingWorker.cpp
    src/pipeline/FileScanner.cpp
    src/monitor/SystemMonitor.cpp
    src/monitor/MonitorWorker.cpp
    src/logging/Logger.cpp
    src/logging/LogModel.cpp
    src/ui/MainWindow.cpp
    src/ui/SidebarWidget.cpp
    src/ui/panels/InputPanel.cpp
    src/ui/panels/SettingsPanel.cpp
    src/ui/panels/ProgressPanel.cpp
    src/ui/widgets/CircularProgressWidget.cpp
    src/ui/widgets/SystemStatsWidget.cpp
    src/ui/widgets/LogPanel.cpp
    src/ui/widgets/JobListWidget.cpp
    src/ui/widgets/ToggleSwitch.cpp
    src/ui/widgets/ModelDownloadDialog.cpp
)

set(HEADERS
    src/core/AudioExtractor.h
    src/core/FfmpegLocator.h
    src/core/TranscriptionEngine.h
    src/core/TranscriptSegment.h
    src/core/AudioPieces.h
    src/core/CueBuilder.h
    src/core/MediaProbe.h
    src/core/SubtitleLayout.h
    src/core/TranslationEngine.h
    src/core/LlmTranslator.h
    src/core/HttpJson.h
    src/core/SubtitleWriter.h
    src/core/VideoEmbedder.h
    src/pipeline/Job.h
    src/pipeline/JobQueue.h
    src/pipeline/BatchProcessor.h
    src/pipeline/ProcessingWorker.h
    src/pipeline/FileScanner.h
    src/monitor/SystemMonitor.h
    src/monitor/MonitorWorker.h
    src/logging/Logger.h
    src/logging/LogModel.h
    src/ui/MainWindow.h
    src/ui/AppSettings.h
    src/ui/SidebarWidget.h
    src/ui/panels/InputPanel.h
    src/ui/panels/SettingsPanel.h
    src/ui/panels/ProgressPanel.h
    src/ui/widgets/CircularProgressWidget.h
    src/ui/widgets/SystemStatsWidget.h
    src/ui/widgets/LogPanel.h
    src/ui/widgets/JobListWidget.h
    src/ui/widgets/ToggleSwitch.h
    src/ui/widgets/ModelDownloadDialog.h
)

# transcribe.cpp (and the ggml copy inside it) is fetched at a pinned commit
# into third_party/transcribe.cpp; see the Makefile and release.yml.
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/third_party/transcribe.cpp/CMakeLists.txt")
    message(FATAL_ERROR
        "third_party/transcribe.cpp is missing. Run 'make transcribe' "
        "(macOS) or fetch the pinned commit as README.md describes.")
endif()
set(TRANSCRIBE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(TRANSCRIBE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(TRANSCRIBE_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(TRANSCRIBE_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_SOURCE_DIR}/third_party/transcribe.cpp EXCLUDE_FROM_ALL)
# transcribe.cpp v0.6.0 sets its public include path with CMAKE_SOURCE_DIR,
# which is this project's root when it is a subdirectory. Add the real path.
target_include_directories(transcribe PUBLIC
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/third_party/transcribe.cpp/include>)

qt_add_resources(RESOURCES resources/app.qrc)

# Silero VAD v6.2 (MIT license, 1.2 MB). When Cohere repeats a token in a
# piece of audio, the app finds the speech in that piece with this model and
# transcribes it again (see src/core/TranscriptionEngine.cpp). The model goes
# into the executable as a Qt resource. Without network access, download the
# file once and give its path in SGA_VAD_MODEL.
set(SGA_VAD_URL
    "https://huggingface.co/handy-computer/silero-vad-v6.2-gguf/resolve/main/silero-vad-v6.2-F32.gguf")
set(SGA_VAD_SHA256
    "0d871a800c420fdd5d1b17a3aea4296d1c39608f0ff4a9295eb76457eb1c88e6")
set(SGA_VAD_MODEL "" CACHE FILEPATH
    "Local silero-vad-v6.2-F32.gguf (empty: download it)")
if(SGA_VAD_MODEL)
    set(_vad_model "${SGA_VAD_MODEL}")
else()
    set(_vad_model "${CMAKE_BINARY_DIR}/vad/silero-vad-v6.2-F32.gguf")
    if(NOT EXISTS "${_vad_model}")
        message(STATUS "Downloading the Silero VAD model")
        file(DOWNLOAD "${SGA_VAD_URL}" "${_vad_model}"
             EXPECTED_HASH SHA256=${SGA_VAD_SHA256} TLS_VERIFY ON
             STATUS _vad_status)
        list(GET _vad_status 0 _vad_code)
        if(NOT _vad_code EQUAL 0)
            file(REMOVE "${_vad_model}")
            message(FATAL_ERROR "Could not download the Silero VAD model "
                "(${_vad_status}). Download ${SGA_VAD_URL} and give its "
                "path with -DSGA_VAD_MODEL=<file>.")
        endif()
    endif()
endif()
file(SHA256 "${_vad_model}" _vad_hash)
if(NOT _vad_hash STREQUAL SGA_VAD_SHA256)
    message(FATAL_ERROR "${_vad_model} is not silero-vad-v6.2-F32.gguf "
        "(SHA-256 ${_vad_hash}, expected ${SGA_VAD_SHA256}).")
endif()
set_source_files_properties("${_vad_model}" PROPERTIES
    QT_RESOURCE_ALIAS "silero-vad.gguf")

# Puts the VAD model into <target> as :/vad/silero-vad.gguf.
function(sga_add_vad_model target)
    qt_add_resources(${target} "vad_model" PREFIX "/vad"
        FILES "${_vad_model}")
endfunction()

if(WIN32)
    set(APP_SOURCES ${SOURCES} ${HEADERS} ${RESOURCES} resources/app.rc)
    add_executable(SubtitleGeneratorAI WIN32 ${APP_SOURCES})
else()
    add_executable(SubtitleGeneratorAI ${SOURCES} ${HEADERS} ${RESOURCES})
endif()

target_include_directories(SubtitleGeneratorAI PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(SubtitleGeneratorAI PRIVATE
    Qt6::Widgets
    Qt6::Core
    Qt6::Concurrent
    Qt6::Network
)

target_link_libraries(SubtitleGeneratorAI PRIVATE transcribe)

if(WIN32)
    target_link_libraries(SubtitleGeneratorAI PRIVATE
        pdh
        psapi
        winmm
    )
endif()

if(APPLE)
    # GPU utilisation via the IOAccelerator PerformanceStatistics dictionary
    target_link_libraries(SubtitleGeneratorAI PRIVATE
        "-framework IOKit"
        "-framework CoreFoundation"
    )
endif()

if(MSVC)
    target_compile_options(SubtitleGeneratorAI PRIVATE /W3 /O2)
else()
    target_compile_options(SubtitleGeneratorAI PRIVATE -Wall -O2)
endif()

sga_add_vad_model(SubtitleGeneratorAI)

set_target_properties(SubtitleGeneratorAI PROPERTIES
    OUTPUT_NAME "SubtitleGeneratorAI"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# BUNDLE is for -DCMAKE_MACOSX_BUNDLE=ON (make app, release.yml). CMake stops
# with an error when a bundle target has no BUNDLE DESTINATION.
install(TARGETS SubtitleGeneratorAI RUNTIME DESTINATION . BUNDLE DESTINATION .)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/bin/" DESTINATION bin)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/models/" DESTINATION models)

if(SGA_BUILD_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()

    # sga_add_test(<name> LABEL <unit|pipeline> SOURCES ... LIBS ...)
    # Label "unit" needs no model. Label "pipeline" needs the models and the
    # audio that tests/tst_pipeline.cpp names, and skips without them.
    # On Windows, a Qt Test program writes its log only to a file, so each
    # test runs through cmake/RunQtTest.cmake, which prints the file. Set
    # SGA_QTEST_LOG_FILE=ON on another OS to test that script.
    option(SGA_QTEST_LOG_FILE "Run each test through cmake/RunQtTest.cmake"
           ${WIN32})
    function(sga_add_test name)
        cmake_parse_arguments(T "" "LABEL" "SOURCES;LIBS" ${ARGN})
        add_executable(${name} tests/${name}.cpp ${T_SOURCES})
        target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/src)
        target_link_libraries(${name} PRIVATE Qt6::Core Qt6::Test ${T_LIBS})
        set_target_properties(${name} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
        if(SGA_QTEST_LOG_FILE)
            add_test(NAME ${name} COMMAND ${CMAKE_COMMAND}
                -DTEST_EXE=$<TARGET_FILE:${name}>
                -DTEST_LOG=${CMAKE_BINARY_DIR}/tests/${name}.log
                -P ${CMAKE_SOURCE_DIR}/cmake/RunQtTest.cmake)
        else()
            add_test(NAME ${name} COMMAND ${name})
        endif()
        set_tests_properties(${name} PROPERTIES LABELS ${T_LABEL})
    endfunction()

    sga_add_test(tst_cuebuilder LABEL unit
        SOURCES src/core/CueBuilder.cpp)
    sga_add_test(tst_audiopieces LABEL unit
        SOURCES src/core/AudioPieces.cpp src/core/AudioPieces.h)
    sga_add_test(tst_layout LABEL unit
        SOURCES src/core/SubtitleLayout.cpp src/core/SubtitleLayout.h
                src/core/CueBuilder.cpp
        LIBS Qt6::Gui)
    set_tests_properties(tst_layout PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    sga_add_test(tst_jobqueue LABEL unit
        SOURCES src/pipeline/JobQueue.cpp src/pipeline/JobQueue.h)
    sga_add_test(tst_translation LABEL unit
        SOURCES src/core/TranslationEngine.cpp src/core/TranslationEngine.h
                src/core/HttpJson.cpp src/core/HttpJson.h
                tests/FakeTranslateServer.h
        LIBS Qt6::Network)
    sga_add_test(tst_llmtranslation LABEL unit
        SOURCES src/core/LlmTranslator.cpp src/core/LlmTranslator.h
                src/core/TranslationEngine.cpp src/core/TranslationEngine.h
                src/core/HttpJson.cpp src/core/HttpJson.h
                tests/FakeTranslateServer.h
        LIBS Qt6::Network)
    sga_add_test(tst_settings LABEL unit
        SOURCES src/ui/panels/SettingsPanel.cpp src/ui/panels/SettingsPanel.h
                src/ui/AppSettings.h
                src/ui/widgets/ToggleSwitch.cpp src/ui/widgets/ToggleSwitch.h
                src/ui/widgets/ModelDownloadDialog.cpp
                src/ui/widgets/ModelDownloadDialog.h
                src/core/TranscriptionEngine.cpp
                src/core/TranscriptionEngine.h
                src/core/AudioPieces.cpp src/core/AudioPieces.h
                src/core/CueBuilder.cpp
                src/core/TranslationEngine.cpp src/core/TranslationEngine.h
                src/core/HttpJson.cpp src/core/HttpJson.h
                src/logging/Logger.cpp src/logging/Logger.h
        LIBS Qt6::Widgets Qt6::Network transcribe)
    set_tests_properties(tst_settings PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    sga_add_test(tst_progresspanel LABEL unit
        SOURCES src/ui/panels/ProgressPanel.cpp src/ui/panels/ProgressPanel.h
                src/ui/widgets/JobListWidget.cpp src/ui/widgets/JobListWidget.h
                src/ui/widgets/CircularProgressWidget.cpp
                src/ui/widgets/CircularProgressWidget.h
        LIBS Qt6::Widgets)
    # The offscreen platform needs no screen, so the test runs on CI.
    set_tests_properties(tst_progresspanel PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    sga_add_test(tst_pipeline LABEL pipeline
        SOURCES src/pipeline/BatchProcessor.cpp src/pipeline/BatchProcessor.h
                src/pipeline/JobQueue.cpp src/pipeline/JobQueue.h
                src/pipeline/ProcessingWorker.cpp
                src/pipeline/ProcessingWorker.h
                src/core/AudioExtractor.cpp src/core/AudioExtractor.h
                src/core/FfmpegLocator.cpp
                src/core/TranscriptionEngine.cpp
                src/core/TranscriptionEngine.h
                src/core/AudioPieces.cpp src/core/AudioPieces.h
                src/core/CueBuilder.cpp
                src/core/MediaProbe.cpp src/core/MediaProbe.h
                src/core/SubtitleLayout.cpp src/core/SubtitleLayout.h
                src/core/TranslationEngine.cpp src/core/TranslationEngine.h
                src/core/HttpJson.cpp src/core/HttpJson.h
                src/core/LlmTranslator.cpp src/core/LlmTranslator.h
                src/core/SubtitleWriter.cpp src/core/SubtitleWriter.h
                src/core/VideoEmbedder.cpp src/core/VideoEmbedder.h
                src/logging/Logger.cpp src/logging/Logger.h
                tests/FakeTranslateServer.h
        LIBS Qt6::Gui Qt6::Network transcribe)
    # Qt font metrics need a QGuiApplication; offscreen needs no screen.
    sga_add_vad_model(tst_pipeline)
    set_tests_properties(tst_pipeline PROPERTIES TIMEOUT 1800
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
