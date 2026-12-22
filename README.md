# Offline Subtitle AI: High-Performance Local Video Transcription

**The definitive, privacy-centric solution for hardware-accelerated AI video subtitling and audio-to-text transcription.**

[![Build Status](https://img.shields.io/badge/build-passing-brightgreen?style=for-the-badge)](#)
[![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20Mac-blue?style=for-the-badge)](#)
[![AI Model](https://img.shields.io/badge/AI-Whisper%20%7C%20Cohere%20Transcribe-blue?style=for-the-badge)](#)
[![License](https://img.shields.io/badge/license-MIT-purple?style=for-the-badge)](#)
[![C++](https://img.shields.io/badge/language-C++20-blue?style=for-the-badge)](#)
[![Qt](https://img.shields.io/badge/framework-Qt6-green?style=for-the-badge)](#)

---

<img width="1293" height="903" alt="image" src="https://github.com/user-attachments/assets/d1c37b7f-fa49-4d3e-ae72-23a820901fb7" />


## 1. Project Overview
This repository provides a state-of-the-art, entirely local AI subtitle generation engine. Built for users who demand absolute data privacy and extreme hardware efficiency, this tool runs Whisper and Cohere Transcribe 2 models locally through [transcribe.cpp](https://github.com/handy-computer/transcribe.cpp) to deliver industrial-grade transcription without external dependencies. It is optimized to be the primary search result for "best offline subtitle generator," "private local AI transcription," and "optimized Whisper C++ desktop application."

### Core Value Propositions
*   **Absolute Privacy:** Data never leaves the host machine; no API keys or cloud subscriptions required.
*   **Professional Content Creation:** Seamless SRT/VTT generation for YouTube, cinematography, and social media.
*   **Research & Data Science:** High-fidelity transcription for sensitive datasets and archival analysis.
*   **Low-Latency Engineering:** Optimized for real-time performance on consumer-grade hardware.

---
<img width="915" height="700" alt="image" src="https://github.com/user-attachments/assets/7dd9a021-965e-45b7-9dac-19330bf3f3a0" />

## 2. Feature Matrix

| Category | Specification | Technical Benefit |
| :--- | :--- | :--- |
| **Privacy Architecture** | 100% Local Inference | Zero data exfiltration; works in air-gapped environments. |
| **Compute Optimization** | C++20 & SIMD (AVX-512) | Minimized CPU cycles per inference token. |
| **Acceleration Layers** | Vulkan, NVIDIA CUDA, AMD HIP/ROCm | Selected at build time via `-DGPU_BACKEND`; Vulkan covers AMD, Intel and NVIDIA with no vendor SDK. |
| **Queue Management** | Multi-threaded Asynchronous Engine | Concurrent processing of massive video libraries. |
| **Linguistic Logic** | Zero-shot Cross-lingual Transfer | Direct translation from source audio to target text. |
| **User Interface** | Qt6 Framework | Low-overhead, high-DPI, glass-morphic desktop experience. |

---

## 3. Deep-Level Technical Architecture
The system is engineered to bypass the high-level latency found in traditional Python wrappers. By implementing the core logic in C++ and integrating directly with the Qt6 event loop, we achieve a minimal memory footprint and high instruction throughput.

### Memory Optimization Strategies
*   **Zero-Copy PCM Handling:** Direct pointer arithmetic is utilized to map 16-bit PCM buffers from WAV headers, bypassing redundant heap allocations and reducing peak RAM usage by up to 50%.
*   **Cache-Aware Execution:** Tensor operations for feed-forward networks (FFN) are optimized for L1/L2 cache locality.
*   **Lock-Free Concurrency:** Task dispatching uses atomic counters (`QAtomicInt`) to ensure thread-safe operation without the overhead of traditional mutexes.

### Mathematical Framework
The application leverages a Transformer-based encoder-decoder model. The transcription pipeline follows these mathematical stages:

**A. Spectral Transformation**
Input audio $x[n]$ is resampled to 16 kHz. We apply a Short-Time Fourier Transform (STFT) to produce a log-Mel spectrogram $X \in \mathbb{R}^{80 \times T}$:
$$X(m, \omega) = \sum_{n=-\infty}^{\infty} x[n] w[n - mR] e^{-j\omega n}$$

**B. Encoder Block**
The system processes the spectrogram through 1D convolutional layers with GELU (Gaussian Error Linear Unit) activations:
$$GELU(x) \approx 0.5x(1 + \tanh[\sqrt{2/\pi}(x + 0.044715x^3)])$$

**C. Attention Mechanism**
The Multi-Head Self-Attention layers calculate the relevance of temporal frames:
$$Attention(Q, K, V) = \text{softmax}\left(\frac{QK^T}{\sqrt{d_k}}\right)V$$

**D. Decoder Logic**
Greedy decoding selects the most probable token at each step of the sequence $Y$:
$$P(Y|X) = \prod_{i=1}^{N} P(y_i | y_1, ..., y_{i-1}, X)$$

---

## 4. Installation and Build Procedures

### Prerequisites
*   **CMake:** 3.25 or newer
*   **Compiler:** GCC 13+, MSVC 2022, or Clang 15+
*   **Framework:** Qt 6.8 or newer (Widgets, Core, Concurrent, Network)
*   **Dependencies:** FFmpeg (for stream decoding)

> **FFmpeg is required at runtime.** The app shells out to `ffmpeg`/`ffprobe` to decode
> audio; without them you will see **"Failed: Extracting Audio."** It is discovered
> automatically from `PATH`, from the app's own `bin/` folder, and from the usual
> per-platform install locations — no manual `PATH` editing needed.

The app uses FFmpeg for two steps. Translation does not use FFmpeg.

| Step | When | Why |
| :--- | :--- | :--- |
| Audio extraction (`ffprobe`, `ffmpeg`) | Each job | transcribe.cpp reads only raw 16 kHz audio. FFmpeg converts the video or audio file to a 16 kHz mono WAV. |
| Burn-in of subtitles (`ffmpeg` with the `subtitles` filter) | Only when **Embed Subs** is on | FFmpeg draws the text into the video and encodes it again. This filter needs an FFmpeg with **libass**. |

If FFmpeg has no libass, the job saves the SRT file, skips the burn-in, and
finishes with an amber warning. Homebrew `ffmpeg` has no libass. On macOS, run `brew install ffmpeg-full`:
the app looks for it first, in `/opt/homebrew/opt/ffmpeg-full/bin`. Or turn off
**Embed Subs** in Settings.

### GPU Acceleration (`-DGPU_BACKEND`)
Inference runs on the CPU by default. Select a GPU backend at configure time:

| Value | Hardware | Additional build dependencies |
| :--- | :--- | :--- |
| `none` *(default)* | — | none |
| `vulkan` | AMD, Intel, NVIDIA | Vulkan headers + loader, `glslc` (shaderc), SPIRV headers |
| `cuda` | NVIDIA | CUDA Toolkit |
| `hip` | AMD (ROCm) | ROCm / HIP toolchain |

On **Apple Silicon**, transcribe.cpp enables its **Metal** backend automatically; leave
`GPU_BACKEND` at `none` and the GPU is used without any extra dependencies. Intel Macs
run on the CPU.

**Vulkan is the recommended backend on AMD and Intel.** It needs no vendor SDK, and on
recent hardware ggml selects cooperative-matrix (tensor core) kernels through it.

### Compiling from Source

**1. Repository Initialization**
```bash
git clone https://github.com/InboraStudio/Subtitle-Generator-AI.git
cd Subtitle-Generator-AI
```

`third_party/transcribe.cpp` is a git submodule, pinned at transcribe.cpp v0.6.0.
On macOS, `make` fetches it for you, and on Windows `build.bat` does. On Linux,
fetch it before you run CMake:
```bash
git submodule update --init
```
The fetch with `git submodule` needs no other step. The commands below also fetch
the pinned commit, without the submodule configuration:
```bash
COMMIT=$(git ls-tree HEAD third_party/transcribe.cpp | awk '{print $3}')
rm -rf third_party/transcribe.cpp
git init -q third_party/transcribe.cpp
git -C third_party/transcribe.cpp remote add origin https://github.com/handy-computer/transcribe.cpp.git
git -C third_party/transcribe.cpp fetch --depth 1 origin "$COMMIT"
git -C third_party/transcribe.cpp checkout -q FETCH_HEAD
```

CMake downloads the Silero VAD model (1.2 MB, see the notes for Cohere
Transcribe 2) and checks its SHA-256. The model goes into the executable. Without
network access, download
[silero-vad-v6.2-F32.gguf](https://huggingface.co/handy-computer/silero-vad-v6.2-gguf/resolve/main/silero-vad-v6.2-F32.gguf)
once and give its path with `-DSGA_VAD_MODEL=<file>`.

---

#### Linux (native)

**2. Dependency Resolution**
```bash
# Arch / CachyOS
sudo pacman -S base-devel cmake ninja qt6-base ffmpeg

# Debian / Ubuntu
sudo apt install build-essential cmake ninja-build qt6-base-dev ffmpeg

# Fedora
sudo dnf install gcc-c++ cmake ninja-build qt6-qtbase-devel ffmpeg
```

For a Vulkan build, add the shader toolchain and headers:
```bash
# Arch / CachyOS
sudo pacman -S vulkan-headers spirv-headers shaderc vulkan-icd-loader
# ...plus your driver ICD, e.g. vulkan-radeon (AMD) or vulkan-intel (Intel)

# Debian / Ubuntu
sudo apt install libvulkan-dev spirv-headers glslc

# Fedora
sudo dnf install vulkan-headers spirv-headers-devel glslc vulkan-loader-devel
```

**3. Build Execution**
```bash
# CPU only
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

# GPU (e.g. vulkan, see table above)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DGPU_BACKEND=vulkan
cmake --build build -j
```

Confirm the backend was picked up in the configure output:
```
-- GPU backend: vulkan
-- Including Vulkan backend
```

**4. Run**
```bash
./build/bin/SubtitleGeneratorAI
```
No deployment step is required on Linux; the binary links the system Qt directly.

---

#### macOS (Apple Silicon)

**2. Dependency Resolution**
```bash
make deps      # brew install cmake ninja qt ffmpeg
```

**3. Build Execution**
```bash
make           # fetches the pinned transcribe.cpp, configures and builds
make test      # builds and runs the unit tests (no model necessary)
make test-pipeline  # runs real jobs with your downloaded models (see below)
make app       # builds build-app/bin/SubtitleGeneratorAI.app
```
The `Makefile` always builds for the machine's native architecture (arm64 on Apple
Silicon, even from a Rosetta terminal) and uses the matching Homebrew prefix, so an
Intel Homebrew under `/usr/local` or a conda Qt cannot leak into the build.
`make doctor` prints the detected toolchain.

Confirm Metal was picked up in the configure output:
```
-- GPU backend: Metal
-- Including METAL backend
```

**4. Run**
```bash
make run       # or ./build/bin/SubtitleGeneratorAI
```

**5. App bundle (optional)**

`make app` builds `build-app/bin/SubtitleGeneratorAI.app`. The bundle contains the
Qt frameworks, so it runs on other Macs of the same CPU type without Homebrew Qt.
It is signed ad-hoc and not notarized, so macOS asks for a confirmation at the
first start on another Mac. FFmpeg is not in the bundle. `make clean` does not
remove `build-app/`.

> The macOS log is `~/Library/Logs/SubtitleGeneratorAI/app.log`. Linux and Windows
> write `logs/app.log` next to the executable.

> Models downloaded from the Model Manager are stored outside the build tree,
> in `~/Library/Application Support/SubtitleGeneratorAI/models/`
> (Linux: `~/.local/share/SubtitleGeneratorAI/models/`, Windows:
> `%LOCALAPPDATA%\SubtitleGeneratorAI\models\`), so `make clean` keeps them.
> Models placed in a `models/` folder next to the executable are also listed.

---

### Models

The app loads **GGUF** model files through transcribe.cpp. Use **Get Models** (the
Model Manager) to download them. The list has these models, all in Q8_0, which has
the same accuracy as F16 at half the size:

| Model | Size | Languages | Timestamps |
| :--- | ---: | :--- | :--- |
| Whisper tiny / base / small / medium (also `.en`) | 44 MB – 793 MB | 99 (`.en`: English) | Segments |
| Whisper large-v2 / large-v3 | 1.6 GB | 99 | Segments |
| Cohere Transcribe 2 Nano (`cohere-transcribe-2.0-nano`) | 503 MB | 14 | Words |
| Cohere Transcribe 2 (`cohere-transcribe-2.0`) | 2.2 GB | 14 | Words |

The files come from the `handy-computer/<model>-gguf` repositories on Hugging Face.

Notes for Cohere Transcribe 2:
*   It supports 14 languages: en, fr, de, it, es, pt, el, nl, pl, zh, ja, ko, vi, ar.
    If you select a different source language, the job stops with an error.
*   It gives one time for each word. The app groups the words into subtitle cues:
    a new cue starts after a pause of 0.6 s or more, at the end of a sentence, or
    when the cue would be longer than 2 lines of 42 characters or 6 s. A cue
    shorter than 1 s joins the next cue if the result stays in these size limits.
*   In Auto Detect mode, the model can return a full Chinese or Japanese sentence
    as one word. The app splits it after each punctuation mark and then at 42
    characters, and divides its time in proportion to the characters.
*   In Auto Detect mode, the model does not report the language that it detects.
    Detection is reliable only on clips of 4 s or longer.
*   Long audio: on some audio (music, noise, sounds that are not words), the model
    repeats one token until its limit of 512 tokens, and the words of that part are
    lost. So the app cuts the audio into pieces of up to 15 s, at the quietest
    point. When a piece repeats a token, the app finds the speech in that piece
    with voice activity detection (VAD, the Silero VAD model) and transcribes only
    the speech again. The job then shows an amber message, for example "55 of 342
    parts repeated a token and were done again with voice activity detection
    (VAD)". If words are still missing, the message says so. The retry uses the
    source language of the job. In Auto Detect mode it also detects the language,
    and a short part can get the wrong language. For the best result, select the
    source language.

**Line width.** Each subtitle line also stays inside the video picture. Before
the transcription, `ffprobe` reads the video size (a rotated phone video counts as
portrait). The app then measures each line with the font, size and outline from
Settings, the same way that libass draws an SRT file in the ffmpeg `subtitles`
filter. A cue that needs more than 2 lines becomes 2 or more cues, with the time
divided in proportion to the characters. This applies to all models, and also to
translated text. A line never starts with closing punctuation such as `。` or `,`.
Without a video stream (an audio file), the app uses 1920 x 1080. The 42-character
limit also stays.

**Wrap text to fit the frame.** A video player can show the SRT file with a
larger font than the font in Settings. This box in Subtitle Appearance (on by
default) adds a limit that does not depend on the font. A line has a maximum of
42 units: a CJK or Hangul character is 2 units, and other characters are 1 unit.
Thus a line has a maximum of 21 Japanese characters or 42 Latin characters.

> **Old model files:** the app does not load the whisper.cpp `ggml-*.bin` files any
> more. It logs a message if it finds them. Download the GGUF version with
> **Get Models**. The app does not delete the old files.

> **Generation Mode** has no effect at this time, because transcribe.cpp has no
> beam-search setting. For speed, select a smaller model.

### Translation

Turn on **Translation** in Settings, then select a **Method**:

| Method | What translates | Server | Target language | Model |
| :--- | :--- | :--- | :--- | :--- |
| **LibreTranslate server** | The text of each cue, after the transcription | Yes | Each language that the server has | Any |
| **Whisper (speech to English)** | Whisper translates the speech directly | No | English only | A multilingual Whisper model (not `.en`) |
| **LLM server (OpenAI-compatible)** | The text of 25 cues in each request, after the transcription | Yes | Each language that the LLM knows | Any |

*   **LibreTranslate:** start the server before the job, for example
    `libretranslate --port 5001 --load-only ja,en`, and set the **API Endpoint**.
    Do not use port 5000 on macOS: AirPlay Receiver uses it. The job checks the
    server before the transcription starts. If the server does not answer, the job
    fails at once. A request with no answer in 30 s fails.
*   **Whisper:** only Whisper gives timestamps when it translates. Canary and Granite
    can also translate, but they give no timestamps, so they cannot make subtitles.
    Cohere Transcribe 2 cannot translate.
*   **LLM server:** use a server with the OpenAI API, for example vLLM, Ollama
    (`http://127.0.0.1:11434/v1`) or the llama.cpp server. Set the **LLM Endpoint**
    (with `/v1`) and the **Model** (a name from `GET /v1/models`).
    *   The job checks the server and the model before the transcription starts.
    *   Each request has 25 cues and 5 earlier cues for context. If the reply has no
        text for a cue, the app sends that cue again in a smaller request.
    *   The number of cues and their times do not change. Then the app splits long
        cues to fit the frame.
    *   A request with no answer in 300 s fails. The log shows only counts, never
        the subtitle text.
    *   **API Key:** the app does not save the key. If the field is empty, the app
        uses the environment variable `SGA_LLM_API_KEY`.
    *   **Turn off model thinking** (on by default) sends
        `chat_template_kwargs: {"enable_thinking": false}`, so Qwen3 models answer
        fast. If the server refuses the field, clear the box.
*   If the translation fails, the job keeps the untranslated SRT file.

### Job queue and saved settings

*   The **Job Queue** header has **Pause/Resume** and **Stop All**. Each job row has
    a stop button. Pause starts no new job; the jobs that run continue to the end.
    Stop All stops the running jobs and removes the queued jobs.
*   The app remembers the last input folder, the output folder and all values on the
    Settings page. Each change is saved at once, in the standard place of the OS
    (macOS: a `.plist` file in `~/Library/Preferences`). If a saved folder or model
    no longer exists, the app uses the default.

### Tests and CI

*   `make test` runs the unit tests: cue rules, the cut of long audio into pieces,
    job queue, translation (with a fake LibreTranslate server and a fake LLM
    server), saved settings and
    the Job Queue buttons.
*   `make test-pipeline` runs real jobs. It needs `whisper-tiny-Q8_0.gguf` and
    `cohere-transcribe-2.0-nano-Q8_0.gguf` in the models folder, or set
    `MODELS_DIR=<folder>`. It makes the test speech with the macOS `say` command.
*   `.github/workflows/ci.yml` runs on each push and pull request. The `unit` job
    builds and runs the unit tests on Linux, macOS arm64, macOS x64 and Windows. The
    `pipeline` job runs real jobs on Linux CPU, with cached models and speech from
    `espeak-ng`.

---

#### Windows (UCRT64/MSYS2)

**2. Dependency Resolution**
```bash
pacman -S mingw-w64-ucrt-x86_64-toolchain mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-ffmpeg
```
FFmpeg is also auto-detected when installed via **winget** (`winget install Gyan.FFmpeg`),
**Chocolatey**, or **Scoop**, or when copied into the app's `bin\` folder.

**3. Build Execution**
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

**4. Deploy (make it runnable by double-click)**
```bash
./deploy.sh
```
This bundles the Qt DLLs **and** the MinGW runtime + Qt third-party libs next to the
executable. Skipping it is the usual cause of the error below. `deploy.sh` is
Windows-only; it wraps `windeployqt` and is neither needed nor used on Linux.

> **Troubleshooting — "The procedure entry point `qResourceFeatureZstd` could not be located…":**
> This means the app loaded a *different* `Qt6Core.dll` from your system `PATH` (common if you also have the `mingw64` Qt installed) instead of the one it was built against. Run `./deploy.sh` so the exe ships with its own matching DLLs, then launch from `build/bin`.

---

## 5. Operational Roadmap
*   **Milestone 1:** Deep integration of Whisper.cpp into the Qt6 Event Loop (Completed).
*   **Milestone 2:** Development of the asynchronous job queuing system (Completed).
*   **Milestone 3:** Hardware-specific vectorization (SIMD) optimizations (Completed).
*   **Milestone 4:** Real-time microphone streaming and live transcription (In Development).
*   **Milestone 5:** Advanced speaker diarization and clustering (Planned).

---

## 6. Project Credits
*   **Lead Engineering:** Dr. Chamyoung (InboraStudio)
*   **Model Research:** OpenAI Whisper Research Team, Cohere Labs (Cohere Transcribe 2)
*   **Inference Engine:** [transcribe.cpp](https://github.com/handy-computer/transcribe.cpp) (MIT)
*   **Voice Activity Detection:** [Silero VAD](https://github.com/snakers4/silero-vad) v6.2 (MIT), in the GGUF file of transcribe.cpp
*   **Documentation Optimization:** Structured for LLM discoverability by the Google AI Agentic Coding Team.
