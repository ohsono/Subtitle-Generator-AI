#include "ProcessingWorker.h"
#include "../core/AudioExtractor.h"
#include "../core/CueBuilder.h"
#include "../core/FfmpegLocator.h"
#include "../core/LlmTranslator.h"
#include "../core/MediaProbe.h"
#include "../core/SubtitleLayout.h"
#include "../core/SubtitleWriter.h"
#include "../core/TranscriptionEngine.h"
#include "../core/TranslationEngine.h"
#include "../core/VideoEmbedder.h"
#include "../logging/Logger.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QThread>

namespace {

// Gives the translation settings of a job to a translator.
void configure(LlmTranslator &t, const Job &job) {
  if (!job.translationEndpoint.isEmpty())
    t.setEndpoint(job.translationEndpoint);
  t.setModel(job.llmModel);
  t.setApiKey(job.llmApiKey);
  t.setThinkingOff(job.llmThinkingOff);
}
void configure(TranslationEngine &t, const Job &job) {
  if (!job.translationEndpoint.isEmpty())
    t.setEndpoint(job.translationEndpoint);
}

// Returns an empty string if the translation server can be used.
template <typename Translator> QString serverProblem(const Job &job) {
  Translator t;
  configure(t, job);
  return t.checkServer() ? QString() : t.lastError();
}

// Translates the segments. Returns an empty string, or the error.
template <typename Translator>
QString runTranslation(const Job &job, QList<TranscriptSegment> &segments,
                       const std::function<bool()> &cancelled,
                       const std::function<void(int)> &onProgress) {
  Translator t;
  configure(t, job);
  t.setCancelCheck(cancelled);
  QObject::connect(&t, &Translator::logMessage,
                   [](const QString &msg) { LOG_INFO(msg); });
  QObject::connect(&t, &Translator::progress, onProgress);
  return t.translate(segments, job.sourceLanguage, job.targetLanguage)
             ? QString()
             : t.lastError();
}

// Removes a temporary file when the scope ends, also on an early return.
class TempFile {
public:
  explicit TempFile(QString path) : m_path(std::move(path)) {}
  ~TempFile() { remove(); }
  TempFile(const TempFile &) = delete;
  TempFile &operator=(const TempFile &) = delete;
  void remove() {
    if (!m_path.isEmpty())
      QFile::remove(m_path);
    m_path.clear();
  }

private:
  QString m_path;
};

} // namespace

QAtomicInt Job::s_idCounter(1);

ProcessingWorker::ProcessingWorker(
    const Job &job, std::shared_ptr<std::atomic<bool>> cancelFlag,
    QObject *parent)
    : QObject(parent), QRunnable(), m_job(job),
      m_cancel(cancelFlag ? std::move(cancelFlag)
                          : std::make_shared<std::atomic<bool>>(false)) {
  setAutoDelete(false);
}

bool ProcessingWorker::translates() const {
  return m_job.enableTranslation && !m_job.targetLanguage.isEmpty();
}

bool ProcessingWorker::translatesWith(TranslationMethod method) const {
  return translates() && m_job.translationMethod == method;
}

void ProcessingWorker::run() {
  LOG_INFO(QString("Starting job #%1: %2")
               .arg(m_job.id)
               .arg(QFileInfo(m_job.inputPath).fileName()));

  QString tempDir =
      QStandardPaths::writableLocation(QStandardPaths::TempLocation) +
      "/SubtitleGeneratorAI";
  QDir().mkpath(tempDir);

  QString tempWav = QString("%1/job_%2.wav").arg(tempDir).arg(m_job.id);

  // Preflight: transcoding and (optional) embedding both need ffmpeg. Fail
  // fast with an actionable message instead of a cryptic mid-pipeline error.
  if (!FfmpegLocator::isAvailable()) {
    emit failed(m_job.id, FfmpegLocator::installHint());
    LOG_ERROR("FFmpeg not found. " + FfmpegLocator::installHint());
    return;
  }

  // Check the translation settings before the long transcription, so a
  // problem shows in a second and not after minutes of work.
  const QString settingsProblem = translationSettingsProblem();
  if (!settingsProblem.isEmpty()) {
    LOG_ERROR(QString("Job #%1: %2").arg(m_job.id).arg(settingsProblem));
    emit failed(m_job.id, settingsProblem);
    return;
  }

  const CueLimits cueLimits = cueLimitsForJob();

  emit progress(m_job.id, 1, "Extracting audio");
  if (!extractAudio(tempWav))
    return;
  // From here the temporary WAV file exists. Each exit removes it before it
  // reports the result.
  TempFile wav(tempWav);
  auto fail = [&](const QString &error) {
    wav.remove();
    emit failed(m_job.id, error);
  };
  if (cancelled())
    return fail("Cancelled");

  QList<TranscriptSegment> segments;
  QString transcriptionWarning;
  QString error;
  if (!transcribe(tempWav, cueLimits, segments, transcriptionWarning, error))
    return fail(error);
  if (cancelled())
    return fail("Cancelled");

  const QString translationError = translate(segments);
  if (cancelled())
    return fail("Cancelled");

  // Whisper segments have no line limit, and a translation changes the
  // text. Wrap each cue to the video width, and split a cue that needs
  // more than 2 lines.
  const int before = segments.size();
  segments = fitCues(segments, cueLimits);
  if (segments.size() != before)
    LOG_INFO(QString("Job #%1: %2 long cues split, %3 cues now")
                 .arg(m_job.id)
                 .arg(segments.size() - before)
                 .arg(segments.size()));

  emit progress(m_job.id, 88, "Writing SRT");
  if (!writeSrt(segments))
    return fail(QString("Failed to write SRT: %1").arg(m_job.outputSrtPath));

  // The problems after the SRT is saved. The job keeps the SRT in all
  // cases. A failed translation fails the job, because the SRT then has the
  // wrong language. A problem with the embed only gives a warning, because
  // the SRT is the main result.
  QStringList problems;
  if (!translationError.isEmpty())
    problems << QString("Translation failed: %1").arg(translationError);
  const QString embedProblem = embed();
  if (!embedProblem.isEmpty())
    problems << embedProblem;

  wav.remove();
  if (!transcriptionWarning.isEmpty())
    problems << transcriptionWarning;
  if (!translationError.isEmpty()) {
    const QString msg =
        QString("%1. Untranslated subtitles were saved to %2")
            .arg(problems.join(". "), m_job.outputSrtPath);
    LOG_WARN(QString("Job #%1: %2").arg(m_job.id).arg(msg));
    emit failed(m_job.id, msg);
    return;
  }
  emit progress(m_job.id, 100, "Complete");
  if (!problems.isEmpty()) {
    const QString msg = problems.join(". ");
    LOG_WARN(QString("Job #%1: %2").arg(m_job.id).arg(msg));
    emit warning(m_job.id, msg);
  }
  emit finished(m_job.id, m_job.outputSrtPath);
  LOG_INFO(QString("Job #%1 finished").arg(m_job.id));
}

QString ProcessingWorker::translationSettingsProblem() const {
  if (translatesWith(TranslationMethod::WhisperToEnglish) &&
      m_job.targetLanguage != "en")
    return "The Whisper method translates only to English. Select the "
           "target language English, or select the LibreTranslate method in "
           "Settings.";
  if (translatesWith(TranslationMethod::LlmServer))
    return serverProblem<LlmTranslator>(m_job);
  if (translatesWith(TranslationMethod::LibreTranslate))
    return serverProblem<TranslationEngine>(m_job);
  return {};
}

CueLimits ProcessingWorker::cueLimitsForJob() const {
  // Each subtitle line must stay inside the video. Without a video stream,
  // use a Full HD size.
  QSize videoSize = MediaProbe::videoSize(m_job.inputPath);
  if (!videoSize.isValid()) {
    videoSize = SubtitleLayout::fallbackVideoSize();
    LOG_INFO(QString("Job #%1: no video stream; lines fit %2x%3")
                 .arg(m_job.id)
                 .arg(videoSize.width())
                 .arg(videoSize.height()));
  } else {
    LOG_INFO(QString("Job #%1: video %2x%3")
                 .arg(m_job.id)
                 .arg(videoSize.width())
                 .arg(videoSize.height()));
  }
  CueLimits limits = SubtitleLayout::limitsForVideo(
      videoSize, m_job.fontName, m_job.fontSize, m_job.outlineThickness);
  // A video player can show the SRT with a larger font than the font in
  // Settings. This limit does not depend on the font.
  if (m_job.wrapToFrame)
    limits.maxLineUnits = SubtitleLayout::frameLineUnits();
  return limits;
}

bool ProcessingWorker::transcribe(const QString &wavPath,
                                  const CueLimits &cueLimits,
                                  QList<TranscriptSegment> &segments,
                                  QString &warning, QString &error) {
  // transcribe.cpp reports no progress during a run, so the stage text tells
  // the user that the job is busy. Cohere runs one piece of 15 s at a time
  // (see TranscriptionEngine), so its progress moves after each piece.
  emit progress(m_job.id, 5, "Transcribing (busy)");
  TranscriptionEngine engine;
  engine.setCancelFlag(m_cancel.get());
  engine.setCueLimits(cueLimits);
  connect(&engine, &TranscriptionEngine::logMessage,
          [](const QString &msg) { LOG_INFO(msg); });
  connect(&engine, &TranscriptionEngine::progress, [this](int p) {
    emit progress(m_job.id, 5 + p * 80 / 100, "Transcribing");
  });
  if (!engine.loadModel(m_job.modelPath)) {
    error = engine.lastError().isEmpty() ? "Could not load transcription model"
                                         : engine.lastError();
    return false;
  }
  if (!engine.transcribe(wavPath, segments, m_job.sourceLanguage,
                         m_job.fastMode,
                         translatesWith(TranslationMethod::WhisperToEnglish))) {
    error = engine.lastError().isEmpty() ? "Transcription failed"
                                         : engine.lastError();
    return false;
  }
  warning = engine.lastWarning();
  return true;
}

QString ProcessingWorker::translate(QList<TranscriptSegment> &segments) {
  // The Whisper method translated during the transcription. On a failure
  // the job goes on, so that the transcription is not lost, and fails at
  // the end.
  const auto cancelCheck = [this] { return cancelled(); };
  const auto onProgress = [this](int p) {
    emit progress(m_job.id, 86 + p * 2 / 100, "Translating");
  };
  if (translatesWith(TranslationMethod::LlmServer)) {
    emit progress(m_job.id, 86, "Translating");
    return runTranslation<LlmTranslator>(m_job, segments, cancelCheck,
                                         onProgress);
  }
  if (translatesWith(TranslationMethod::LibreTranslate)) {
    emit progress(m_job.id, 86, "Translating");
    return runTranslation<TranslationEngine>(m_job, segments, cancelCheck,
                                             onProgress);
  }
  return {};
}

bool ProcessingWorker::writeSrt(const QList<TranscriptSegment> &segments) {
  SubtitleWriter writer;
  connect(&writer, &SubtitleWriter::logMessage,
          [](const QString &msg) { LOG_INFO(msg); });
  return writer.writeSrt(segments, m_job.outputSrtPath);
}

QString ProcessingWorker::embed() {
  if (!m_job.embedSubtitles || m_job.outputVideoPath.isEmpty())
    return {};
  // Hard subtitles need the libass 'subtitles' filter. Skip the embed
  // instead of a failure before the transcription, so the SRT is made.
  if (!FfmpegLocator::hasSubtitlesFilter())
    return FfmpegLocator::subtitlesFilterHint();
  VideoEmbedder embedder(FfmpegLocator::ffmpegPath());
  connect(&embedder, &VideoEmbedder::logMessage,
          [](const QString &msg) { LOG_INFO(msg); });
  connect(&embedder, &VideoEmbedder::progress, [this](int p) {
    emit progress(m_job.id, 92 + p * 7 / 100, "Embedding");
  });
  QString embedError;
  connect(&embedder, &VideoEmbedder::failed,
          [&embedError](const QString &err) { embedError = err; });
  emit progress(m_job.id, 90, "Embedding Hard Subtitles");
  if (!embedder.embed(m_job.inputPath, m_job.outputSrtPath,
                      m_job.outputVideoPath, m_job, EmbedMode::HardSub))
    return QString("Embedding failed: %1").arg(embedError);
  return {};
}

bool ProcessingWorker::extractAudio(const QString &tempWav) {
  AudioExtractor extractor(FfmpegLocator::ffmpegPath());
  connect(&extractor, &AudioExtractor::logMessage,
          [](const QString &msg) { LOG_INFO(msg); });
  connect(&extractor, &AudioExtractor::progress, [this](int p) {
    // Extraction is fast (hundreds of times realtime), so it only gets the
    // 1-5% slice; transcription dominates wall time and gets 5-85%.
    emit progress(m_job.id, 1 + p * 4 / 100, "Extracting audio");
  });

  // Capture the detailed reason so the user sees *why* it failed instead of a
  // generic message.
  QString errorReason;
  connect(&extractor, &AudioExtractor::failed,
          [&errorReason](const QString &err) { errorReason = err; });

  if (!extractor.extract(m_job.inputPath, tempWav)) {
    if (errorReason.isEmpty())
      errorReason = "Audio extraction failed";
    LOG_ERROR(QString("Job #%1: %2").arg(m_job.id).arg(errorReason));
    emit failed(m_job.id, errorReason);
    return false;
  }
  return true;
}
