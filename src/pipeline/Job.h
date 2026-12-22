#pragma once
#include <QAtomicInt>
#include <QFileInfo>
#include <QString>
#include <QStringList>

enum class JobStatus {
  Queued,
  Extracting,
  Transcribing,
  Translating,
  Writing,
  Embedding,
  Completed,
  Failed,
  Cancelled
};

// How the job translates the subtitles when enableTranslation is true.
enum class TranslationMethod {
  LibreTranslate,   // Text of each cue to a LibreTranslate server.
  WhisperToEnglish, // Whisper translates the speech to English. No server.
  LlmServer,        // Batches of cues to an OpenAI-compatible LLM server.
};

// The output path of a job without the extension: the output folder plus the
// name of the input file. A folder that ends in a slash gives no "//".
// QDir::cleanPath() is not used, because on Windows it keeps a "//" at the
// start (a network path), so the folder "/" gave "//name".
inline QString outputBasePath(const QString &outputDir,
                              const QString &inputPath) {
  QString dir = outputDir;
  while (dir.size() > 1 && (dir.endsWith('/') || dir.endsWith('\\')))
    dir.chop(1);
  if (!dir.endsWith('/') && !dir.endsWith('\\'))
    dir += '/';
  return dir + QFileInfo(inputPath).completeBaseName();
}

struct Job {
  int id = 0;
  QString inputPath;
  QString outputDirectory;
  QString outputSrtPath;
  QString outputVideoPath;
  QString modelPath;
  QString sourceLanguage;
  QString targetLanguage;
  bool enableTranslation = false;
  QString translationEndpoint;
  TranslationMethod translationMethod = TranslationMethod::LibreTranslate;
  // For TranslationMethod::LlmServer. translationEndpoint is then the base
  // URL of the API, for example http://127.0.0.1:8000/v1.
  QString llmModel;
  QString llmApiKey;
  bool llmThinkingOff = true;
  bool embedSubtitles = false;
  bool fastMode = false;

  // Subtitle styling options
  QString fontName = "Arial";
  int fontSize = 24;
  QString fontColorHex = "FFFFFF";
  int outlineThickness = 2;
  int alignment = 2; // 2=BottomCenter
  // Wrap each line to SubtitleLayout::frameLineUnits(), so that it fits
  // the frame also in a video player with a large font.
  bool wrapToFrame = true;

  JobStatus status = JobStatus::Queued;
  int progressPercent = 0;
  QString errorMessage;
  double durationSeconds = 0.0;
  QStringList subtitleLines;

  static QAtomicInt s_idCounter;
  Job() : id(s_idCounter.fetchAndAddOrdered(1)) {}
};
