#pragma once
#include "CueBuilder.h"
#include "TranscriptSegment.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <atomic>

struct transcribe_model;
struct transcribe_session;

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
  bool openModel(const QString &modelPath, bool cpuOnly);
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
  CueLimits m_cueLimits;
};
