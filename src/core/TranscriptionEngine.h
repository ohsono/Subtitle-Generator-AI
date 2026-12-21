#pragma once
#include "AudioPieces.h"
#include "CueBuilder.h"
#include "TranscriptSegment.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <atomic>
#include <memory>
#include <vector>

struct transcribe_model;
struct transcribe_session;
struct transcribe_run_params;
struct transcribe_vad_session;

// Speech-to-text with transcribe.cpp. It loads GGUF models: Whisper and
// Cohere Transcribe 2 (cohere-transcribe-2.0 and cohere-transcribe-2.0-nano).
class TranscriptionEngine : public QObject {
  Q_OBJECT
public:
  explicit TranscriptionEngine(QObject *parent = nullptr);
  ~TranscriptionEngine();

  bool loadModel(const QString &modelPath);
  // fastMode has no effect: transcribe.cpp has no beam-search setting.
  // translateToEnglish: a multilingual Whisper model translates the speech
  // to English text. Other models fail with a message.
  bool transcribe(const QString &wavPath, QList<TranscriptSegment> &outSegments,
                  const QString &language = "auto", bool fastMode = false,
                  bool translateToEnglish = false);
  // Safe to call from another thread. The run stops at the next check.
  void cancel();
  // Also stop the run when this flag becomes true. The flag must outlive the
  // engine. Use it to cancel from a thread that does not own the engine.
  void setCancelFlag(const std::atomic<bool> *flag) { m_externalCancel = flag; }
  // The line limits for the cues that Cohere words make. The engine sets
  // noSpaces itself from the language.
  void setCueLimits(const CueLimits &limits) { m_cueLimits = limits; }
  // A message for the user about the last failure, or empty.
  QString lastError() const { return m_lastError; }
  // After a run that succeeded: a message for the user when some parts of
  // the audio repeated a token (Cohere), or empty.
  QString lastWarning() const { return m_lastWarning; }
  // For tests: do each Cohere piece again with VAD, as if it looped.
  void setAlwaysRetryWithVad(bool on) { m_alwaysRetryWithVad = on; }
  // The Silero VAD model in the resources of the app (see CMakeLists.txt).
  static QString vadModelResource();

  // Per-user, writable model folder outside the build/install tree, so
  // rebuilding or `make clean` never deletes downloaded models.
  static QString userModelsDir();
  // Read-only models bundled next to the executable (see CMake install()).
  static QString bundledModelsDir();
  static QStringList discoverModels(const QString &modelsDir);
  // Models from userModelsDir() then bundledModelsDir(); first name wins.
  static QStringList discoverModels();
  // Old whisper.cpp model files (*.bin) that this engine cannot load.
  static QStringList discoverLegacyModels();
  static QString modelTier(const QString &modelPath);
  bool isModelLoaded() const;
  void unloadModel();

signals:
  void progress(int percent);
  void segmentReady(const TranscriptSegment &segment);
  void logMessage(const QString &msg);

private:
  static constexpr int kSampleRate = 16000;
  struct Collected {
    QList<TimedWord> words;            // With word timestamps.
    QList<TranscriptSegment> segments; // Without word timestamps.
  };

  bool openModel(const QString &modelPath, bool cpuOnly);
  // Returns a transcribe_status. The type stays out of this header, because
  // TranslationEngine.h includes it and its test does not link transcribe.
  int runOnce(const float *pcm, int nSamples, const transcribe_run_params &rp);
  int collect(qint64 offsetSamples, bool useWords, Collected &out);
  bool runPart(const std::vector<float> &pcm, const AudioSpan &span,
               const transcribe_run_params &rp, bool useWords, bool *looped);
  bool transcribePieces(const std::vector<float> &pcm,
                        const transcribe_run_params &rp, bool useWords,
                        Collected &out);
  bool retryWithVad(const std::vector<float> &pcm, const AudioSpan &span,
                    const transcribe_run_params &rp, const QByteArray &language,
                    bool useWords, Collected &out, bool *complete);
  bool ensureVad();
  void freeVad();
  bool fail(const QString &userMessage);
  bool cancelRequested() const;
  static bool abortCallback(void *engine);

  transcribe_model *m_model = nullptr;
  transcribe_session *m_session = nullptr;
  QString m_modelPath;
  QString m_arch;
  QStringList m_languages; // Empty when the model does not list them.
  bool m_autoDetect = false;
  bool m_supportsTranslate = false;
  int m_maxTimestampKind = 0;
  bool m_cpuOnly = false;
  std::atomic<bool> m_cancelled{false};
  const std::atomic<bool> *m_externalCancel = nullptr;
  QString m_lastError;
  QString m_lastWarning;
  CueLimits m_cueLimits;
  bool m_alwaysRetryWithVad = false;
  transcribe_model *m_vadModel = nullptr;
  transcribe_vad_session *m_vadSession = nullptr;
  bool m_vadUnavailable = false;
  std::unique_ptr<QTemporaryDir> m_vadDir;
};
