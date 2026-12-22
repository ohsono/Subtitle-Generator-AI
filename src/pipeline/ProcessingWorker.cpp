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
// Gives the LLM settings of a job to a translator.
void configure(LlmTranslator &t, const Job &job) {
  if (!job.translationEndpoint.isEmpty())
    t.setEndpoint(job.translationEndpoint);
  t.setModel(job.llmModel);
  t.setApiKey(job.llmApiKey);
  t.setThinkingOff(job.llmThinkingOff);
}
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
  const bool translate =
      m_job.enableTranslation && !m_job.targetLanguage.isEmpty();
  const bool whisperTranslate =
      translate &&
      m_job.translationMethod == TranslationMethod::WhisperToEnglish;
  if (whisperTranslate && m_job.targetLanguage != "en") {
    const QString msg =
        "The Whisper method translates only to English. Select the target "
        "language English, or select the LibreTranslate method in Settings.";
    LOG_ERROR(QString("Job #%1: %2").arg(m_job.id).arg(msg));
    emit failed(m_job.id, msg);
    return;
  }
  const bool llmTranslate =
      translate && m_job.translationMethod == TranslationMethod::LlmServer;
  if (llmTranslate) {
    LlmTranslator check;
    configure(check, m_job);
    if (!check.checkServer()) {
      LOG_ERROR(QString("Job #%1: %2").arg(m_job.id).arg(check.lastError()));
      emit failed(m_job.id, check.lastError());
      return;
    }
  } else if (translate && !whisperTranslate) {
    TranslationEngine check;
    if (!m_job.translationEndpoint.isEmpty())
      check.setEndpoint(m_job.translationEndpoint);
    if (!check.checkServer()) {
      LOG_ERROR(QString("Job #%1: %2").arg(m_job.id).arg(check.lastError()));
      emit failed(m_job.id, check.lastError());
      return;
    }
  }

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
  CueLimits cueLimits = SubtitleLayout::limitsForVideo(
      videoSize, m_job.fontName, m_job.fontSize, m_job.outlineThickness);
  // A video player can show the SRT with a larger font than the font in
  // Settings. This limit does not depend on the font.
  if (m_job.wrapToFrame)
    cueLimits.maxLineUnits = SubtitleLayout::frameLineUnits();

  emit progress(m_job.id, 1, "Extracting audio");
  if (!extractAudio(tempWav))
    return;
  if (cancelled()) {
    QFile::remove(tempWav);
    emit failed(m_job.id, "Cancelled");
    return;
  }

  // transcribe.cpp reports no progress during a run, so the stage text tells
  // the user that the job is busy. Cohere runs one piece of 15 s at a time
  // (see TranscriptionEngine), so its progress moves after each piece.
  emit progress(m_job.id, 5, "Transcribing (busy)");
  QStringList srtLines;
  QList<TranscriptSegment> segments;
  QString transcriptionWarning;
  {
    TranscriptionEngine engine;
    engine.setCancelFlag(m_cancel.get());
    engine.setCueLimits(cueLimits);
    connect(&engine, &TranscriptionEngine::logMessage,
            [](const QString &msg) { LOG_INFO(msg); });
    connect(&engine, &TranscriptionEngine::progress, [this](int p) {
      emit progress(m_job.id, 5 + p * 80 / 100, "Transcribing");
    });
    if (!engine.loadModel(m_job.modelPath)) {
      emit failed(m_job.id, engine.lastError().isEmpty()
                                ? "Could not load transcription model"
                                : engine.lastError());
      QFile::remove(tempWav);
      return;
    }
    if (!engine.transcribe(tempWav, segments, m_job.sourceLanguage,
                           m_job.fastMode, whisperTranslate)) {
      emit failed(m_job.id, engine.lastError().isEmpty()
                                ? "Transcription failed"
                                : engine.lastError());
      QFile::remove(tempWav);
      return;
    }
    transcriptionWarning = engine.lastWarning();
  }

  if (cancelled()) {
    QFile::remove(tempWav);
    emit failed(m_job.id, "Cancelled");
    return;
  }

  QString translationError;
  // The Whisper method translated during the transcription.
  if (llmTranslate) {
    emit progress(m_job.id, 86, "Translating");
    LlmTranslator translator;
    configure(translator, m_job);
    translator.setCancelCheck([this] { return cancelled(); });
    connect(&translator, &LlmTranslator::logMessage,
            [](const QString &msg) { LOG_INFO(msg); });
    connect(&translator, &LlmTranslator::progress, [this](int p) {
      emit progress(m_job.id, 86 + p * 2 / 100, "Translating");
    });
    if (!translator.translate(segments, m_job.sourceLanguage,
                              m_job.targetLanguage))
      translationError = translator.lastError();
  } else if (translate && !whisperTranslate) {
    emit progress(m_job.id, 86, "Translating");
    TranslationEngine translator;
    if (!m_job.translationEndpoint.isEmpty())
      translator.setEndpoint(m_job.translationEndpoint);
    translator.setCancelCheck([this] { return cancelled(); });
    connect(&translator, &TranslationEngine::logMessage,
            [](const QString &msg) { LOG_INFO(msg); });
    connect(&translator, &TranslationEngine::progress, [this](int p) {
      emit progress(m_job.id, 86 + p * 2 / 100, "Translating");
    });
    // Keep going on failure so the transcription is not lost, but report the
    // job as failed at the end instead of silently shipping untranslated text.
    if (!translator.translate(segments, m_job.sourceLanguage,
                              m_job.targetLanguage))
      translationError = translator.lastError();
  }

  if (cancelled()) {
    QFile::remove(tempWav);
    emit failed(m_job.id, "Cancelled");
    return;
  }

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
  {
    SubtitleWriter writer;
    connect(&writer, &SubtitleWriter::logMessage,
            [](const QString &msg) { LOG_INFO(msg); });
    if (!writer.writeSrt(segments, m_job.outputSrtPath)) {
      emit failed(m_job.id,
                  QString("Failed to write SRT: %1").arg(m_job.outputSrtPath));
      QFile::remove(tempWav);
      return;
    }
  }

  // The problems after the SRT is saved. The job keeps the SRT in all
  // cases. A failed translation fails the job, because the SRT then has the
  // wrong language. A problem with the embed only gives a warning, because
  // the SRT is the main result.
  QStringList problems;
  if (!translationError.isEmpty())
    problems << QString("Translation failed: %1").arg(translationError);

  if (m_job.embedSubtitles && !m_job.outputVideoPath.isEmpty()) {
    if (!FfmpegLocator::hasSubtitlesFilter()) {
      // Hard subtitles need the libass 'subtitles' filter. Skip the embed
      // instead of a failure before the transcription, so the SRT is made.
      problems << FfmpegLocator::subtitlesFilterHint();
    } else {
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
        problems << QString("Embedding failed: %1").arg(embedError);
    }
  }

  QFile::remove(tempWav);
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
