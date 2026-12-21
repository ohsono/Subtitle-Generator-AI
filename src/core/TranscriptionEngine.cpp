#include "TranscriptionEngine.h"
#include "AudioPieces.h"
#include "CueBuilder.h"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QStandardPaths>
#include <QThread>
#include <vector>

#include "transcribe.h"
#include "transcribe/vad.h"

namespace {

QString statusText(transcribe_status status) {
  return QString::fromUtf8(transcribe_status_string(status));
}

} // namespace

TranscriptionEngine::TranscriptionEngine(QObject *parent) : QObject(parent) {}

TranscriptionEngine::~TranscriptionEngine() {
  unloadModel();
  freeVad();
}

bool TranscriptionEngine::cancelRequested() const {
  return m_cancelled.load() || (m_externalCancel && m_externalCancel->load());
}

bool TranscriptionEngine::abortCallback(void *engine) {
  return static_cast<const TranscriptionEngine *>(engine)->cancelRequested();
}

bool TranscriptionEngine::isModelLoaded() const { return m_session != nullptr; }

void TranscriptionEngine::unloadModel() {
  // A session borrows its model, so free the session first.
  transcribe_session_free(m_session);
  m_session = nullptr;
  transcribe_model_free(m_model);
  m_model = nullptr;
  m_arch.clear();
  m_languages.clear();
  m_autoDetect = false;
  m_supportsTranslate = false;
  m_maxTimestampKind = TRANSCRIBE_TIMESTAMPS_NONE;
}

bool TranscriptionEngine::fail(const QString &userMessage) {
  m_lastError = userMessage;
  emit logMessage("ERROR: " + userMessage);
  return false;
}

bool TranscriptionEngine::openModel(const QString &modelPath, bool cpuOnly) {
  unloadModel();

  transcribe_model_load_params lp;
  transcribe_model_load_params_init(&lp);
  lp.backend = cpuOnly ? TRANSCRIBE_BACKEND_CPU : TRANSCRIBE_BACKEND_AUTO;

  const QByteArray path = modelPath.toUtf8();
  transcribe_status st = transcribe_model_load_file(path.constData(), &lp, &m_model);
  if (st != TRANSCRIBE_OK) {
    emit logMessage(QString("Model load failed (%1): %2")
                        .arg(cpuOnly ? "CPU" : "auto", statusText(st)));
    return false;
  }

  transcribe_session_params sp;
  transcribe_session_params_init(&sp);
  sp.n_threads = qMax(1, QThread::idealThreadCount() - 1);
  st = transcribe_session_init(m_model, &sp, &m_session);
  if (st != TRANSCRIBE_OK) {
    emit logMessage("Session init failed: " + statusText(st));
    unloadModel();
    return false;
  }
  transcribe_set_abort_callback(m_session, abortCallback, this);

  m_arch = QString::fromUtf8(transcribe_model_arch_string(m_model));
  transcribe_capabilities caps;
  transcribe_capabilities_init(&caps);
  if (transcribe_model_get_capabilities(m_model, &caps) == TRANSCRIBE_OK) {
    for (int i = 0; i < caps.n_languages; ++i)
      m_languages.append(QString::fromUtf8(caps.languages[i]));
    m_autoDetect = caps.supports_language_detect;
    m_supportsTranslate = caps.supports_translate;
    m_maxTimestampKind = caps.max_timestamp_kind;
  }
  m_cpuOnly = cpuOnly;
  return true;
}

bool TranscriptionEngine::loadModel(const QString &modelPath) {
  m_lastError.clear();
  emit logMessage(
      QString("Loading model: %1").arg(QFileInfo(modelPath).fileName()));

  static const bool backendsReady = [] {
    // A no-op in this static build; required before the first load otherwise.
    return transcribe_init_backends_default() == TRANSCRIBE_OK;
  }();
  Q_UNUSED(backendsReady);

  if (QFileInfo(modelPath).suffix().compare("bin", Qt::CaseInsensitive) == 0)
    return fail(QString("%1 is an old whisper.cpp model file. Download the GGUF "
                        "version with 'Get Models'.")
                    .arg(QFileInfo(modelPath).fileName()));

  if (!openModel(modelPath, false)) {
    emit logMessage("Retrying on the CPU only");
    if (!openModel(modelPath, true))
      return fail(QString("Could not load model %1")
                      .arg(QFileInfo(modelPath).fileName()));
  }
  m_modelPath = modelPath;
  emit logMessage(QString("Model loaded: arch=%1, device=%2, languages=%3")
                      .arg(m_arch, m_cpuOnly ? "CPU" : "auto",
                           m_languages.isEmpty() ? "any"
                                                 : m_languages.join(',')));
  return true;
}

bool TranscriptionEngine::transcribe(const QString &wavPath,
                                     QList<TranscriptSegment> &outSegments,
                                     const QString &language, bool fastMode,
                                     bool translateToEnglish) {
  Q_UNUSED(fastMode);
  m_cancelled = false;
  m_lastError.clear();
  m_lastWarning.clear();

  if (!m_session)
    return fail("No model loaded");

  const bool autoLang = language.isEmpty() || language == "auto";
  if (autoLang && !m_autoDetect && !m_languages.isEmpty())
    return fail(QString("This model cannot detect the language. Select one of: %1")
                    .arg(m_languages.join(", ")));
  if (!autoLang && !m_languages.isEmpty() && !m_languages.contains(language))
    return fail(QString("This model does not support the language '%1'. "
                        "Supported languages: %2")
                    .arg(language, m_languages.join(", ")));

  // Only Whisper gives timestamps when it translates. Other models that can
  // translate (Canary, Granite) give no timestamps, so no subtitles.
  if (translateToEnglish && (m_arch != "whisper" || !m_supportsTranslate))
    return fail(QString("The model %1 cannot translate speech to English. "
                        "Select a multilingual Whisper model (not .en), or "
                        "select the LibreTranslate method in Settings.")
                    .arg(QFileInfo(m_modelPath).fileName()));

  emit logMessage(QString("%1: %2 [lang=%3]")
                      .arg(translateToEnglish ? "Translating speech to English"
                                              : "Transcribing",
                           QFileInfo(wavPath).fileName(), language));

  QFile f(wavPath);
  if (!f.open(QIODevice::ReadOnly))
    return fail("Cannot open the WAV file");
  const QByteArray data = f.readAll();
  f.close();

  // AudioExtractor writes 16 kHz mono s16le WAV with a 44-byte header.
  const int headerSize = 44;
  if (data.size() <= headerSize)
    return fail("The WAV file is too small");
  const int16_t *raw16 =
      reinterpret_cast<const int16_t *>(data.constData() + headerSize);
  const int nSamples = (data.size() - headerSize) / int(sizeof(int16_t));
  std::vector<float> pcm(nSamples);
  for (int i = 0; i < nSamples; i++)
    pcm[i] = static_cast<float>(raw16[i]) / 32768.0f;

  // Whisper gives its own segments. Models with word timestamps (Cohere
  // Transcribe 2) give words, which CueBuilder groups into cues.
  const bool useWords = m_arch != "whisper" &&
                        m_maxTimestampKind >= TRANSCRIBE_TIMESTAMPS_WORD;

  transcribe_run_params rp;
  transcribe_run_params_init(&rp);
  rp.task = translateToEnglish ? TRANSCRIBE_TASK_TRANSLATE
                               : TRANSCRIBE_TASK_TRANSCRIBE;
  rp.target_language = translateToEnglish ? "en" : nullptr;
  rp.timestamps = useWords ? TRANSCRIBE_TIMESTAMPS_WORD
                           : TRANSCRIBE_TIMESTAMPS_SEGMENT;
  const QByteArray langBytes = language.toUtf8();
  rp.language = autoLang ? nullptr : langBytes.constData();

  Collected out;
  if (m_arch == "cohere_v2") {
    // Cohere loops on some audio and loses the words of that piece (see
    // AudioPieces.h). So the app cuts the audio itself, into pieces of 15 s.
    if (!transcribePieces(pcm, rp, useWords, out))
      return false;
  } else {
    const auto st = transcribe_status(runOnce(pcm.data(), nSamples, rp));
    if (st == TRANSCRIBE_ERR_ABORTED || cancelRequested())
      return fail("Cancelled");
    if (st == TRANSCRIBE_ERR_OUTPUT_TRUNCATED) {
      emit logMessage("WARNING: the model stopped early in a part of the "
                      "audio (output truncated). Some words can be missing.");
    } else if (st != TRANSCRIBE_OK) {
      return fail("Transcription failed: " + statusText(st));
    }
    const QString detected =
        QString::fromUtf8(transcribe_detected_language(m_session));
    if (!detected.isEmpty())
      emit logMessage("Detected language: " + detected);
    collect(0, useWords, out);
  }

  if (useWords) {
    // With an explicit zh or ja hint, Cohere gives one token per word.
    CueLimits limits = m_cueLimits;
    limits.noSpaces = language == "zh" || language == "ja";
    outSegments = buildCues(out.words, limits);
  } else {
    for (TranscriptSegment seg : std::as_const(out.segments)) {
      seg.index = outSegments.size() + 1;
      outSegments.append(seg);
    }
  }

  for (const TranscriptSegment &seg : std::as_const(outSegments))
    emit segmentReady(seg);
  emit progress(100);
  emit logMessage(
      QString("Transcription complete: %1 segments").arg(outSegments.size()));
  return true;
}

int TranscriptionEngine::runOnce(const float *pcm, int nSamples,
                                 const transcribe_run_params &rp) {
  transcribe_status st = transcribe_run(m_session, pcm, nSamples, &rp);
  if (st == TRANSCRIBE_ERR_BACKEND && !m_cpuOnly) {
    // The header documents this status as recoverable on the CPU.
    emit logMessage("GPU run failed (" + statusText(st) +
                    ") - reloading the model on the CPU");
    if (!openModel(m_modelPath, true))
      return st;
    st = transcribe_run(m_session, pcm, nSamples, &rp);
  }
  return st;
}

int TranscriptionEngine::collect(qint64 offsetSamples, bool useWords,
                                 Collected &out) {
  const qint64 offsetMs = offsetSamples * 1000 / kSampleRate;
  int added = 0;
  if (useWords) {
    const int nWords = transcribe_n_words(m_session);
    for (int i = 0; i < nWords; ++i) {
      transcribe_word tw;
      transcribe_word_init(&tw);
      if (transcribe_get_word(m_session, i, &tw) != TRANSCRIBE_OK || !tw.text)
        continue;
      out.words.append({tw.t0_ms + offsetMs, tw.t1_ms + offsetMs,
                        QString::fromUtf8(tw.text)});
      ++added;
    }
    return added;
  }
  const int nSeg = transcribe_n_segments(m_session);
  for (int i = 0; i < nSeg; ++i) {
    transcribe_segment ts;
    transcribe_segment_init(&ts);
    if (transcribe_get_segment(m_session, i, &ts) != TRANSCRIBE_OK || !ts.text)
      continue;
    TranscriptSegment seg;
    seg.startMs = ts.t0_ms + offsetMs;
    seg.endMs = ts.t1_ms + offsetMs;
    seg.text = QString::fromUtf8(ts.text).trimmed();
    if (!seg.text.isEmpty()) {
      out.segments.append(seg);
      ++added;
    }
  }
  return added;
}

// Runs one part of the audio. Returns false on an error or a stop. *looped
// tells if the model looped: the output was truncated, the text repeats, or
// (with word timestamps) the text has no words because the alignment failed.
// The result stays in the session; collect() reads it.
bool TranscriptionEngine::runPart(const std::vector<float> &pcm,
                                  const AudioSpan &span,
                                  const transcribe_run_params &rp,
                                  bool useWords, bool *looped) {
  const auto st = transcribe_status(
      runOnce(pcm.data() + span.start, int(span.end - span.start), rp));
  if (st == TRANSCRIBE_ERR_ABORTED || cancelRequested())
    return fail("Cancelled");
  if (st != TRANSCRIBE_OK && st != TRANSCRIBE_ERR_OUTPUT_TRUNCATED)
    return fail("Transcription failed: " + statusText(st));
  const QString text = QString::fromUtf8(transcribe_full_text(m_session));
  *looped = st == TRANSCRIBE_ERR_OUTPUT_TRUNCATED || AudioPieces::isLoop(text) ||
            (useWords && !text.trimmed().isEmpty() &&
             transcribe_n_words(m_session) == 0);
  return true;
}

bool TranscriptionEngine::transcribePieces(const std::vector<float> &pcm,
                                           const transcribe_run_params &rp,
                                           bool useWords, Collected &out) {
  const QList<AudioSpan> spans =
      AudioPieces::split(pcm.data(), qint64(pcm.size()), kSampleRate);
  if (spans.size() > 1)
    emit logMessage(QString("Long audio: %1 pieces of up to 15 s")
                        .arg(spans.size()));

  QHash<QString, int> detectedCount;
  int looped = 0;
  int lost = 0;
  for (int i = 0; i < spans.size(); ++i) {
    const AudioSpan &span = spans[i];
    bool loop = false;
    if (!runPart(pcm, span, rp, useWords, &loop))
      return false;
    const QString detected =
        QString::fromUtf8(transcribe_detected_language(m_session));
    if (!detected.isEmpty())
      detectedCount[detected]++;

    if (loop || m_alwaysRetryWithVad) {
      ++looped;
      const QString when = QString("%1-%2 s")
                               .arg(span.start / kSampleRate)
                               .arg(span.end / kSampleRate);
      emit logMessage(QString("Piece %1 (%2) repeated a token. Doing it again "
                              "with voice activity detection (VAD).")
                          .arg(i + 1)
                          .arg(when));
      // A short speech part can get the wrong language, so the retry uses the
      // language of the job, or the language that most pieces had.
      QByteArray lang = rp.language ? QByteArray(rp.language) : QByteArray();
      if (lang.isEmpty() && !detectedCount.isEmpty()) {
        auto best = detectedCount.constBegin();
        for (auto it = detectedCount.constBegin(); it != detectedCount.constEnd(); ++it)
          if (it.value() > best.value())
            best = it;
        lang = best.key().toUtf8();
      }
      bool complete = false;
      if (!retryWithVad(pcm, span, rp, lang, useWords, out, &complete))
        return false;
      if (!complete) {
        ++lost;
        emit logMessage(QString("WARNING: piece %1 (%2) still repeated a token "
                                "after VAD. Some of its words are missing.")
                            .arg(i + 1)
                            .arg(when));
      }
    } else {
      collect(span.start, useWords, out);
    }
    emit progress((i + 1) * 100 / spans.size());
  }

  if (!detectedCount.isEmpty())
    emit logMessage("Detected language: " +
                    QStringList(detectedCount.keys()).join(", "));
  if (looped > 0) {
    m_lastWarning =
        QString("%1 of %2 parts repeated a token and were done again with "
                "voice activity detection (VAD)")
            .arg(looped)
            .arg(spans.size());
    if (lost > 0)
      m_lastWarning += QString(". In %1 parts, words are still missing").arg(lost);
    emit logMessage("WARNING: " + m_lastWarning);
  }
  return true;
}

bool TranscriptionEngine::retryWithVad(const std::vector<float> &pcm,
                                       const AudioSpan &span,
                                       const transcribe_run_params &rp,
                                       const QByteArray &language,
                                       bool useWords, Collected &out,
                                       bool *complete) {
  *complete = false;
  if (!ensureVad())
    return true; // The words of this piece are lost; the job continues.

  transcribe_vad_params vp;
  transcribe_vad_params_init(&vp);
  vp.max_speech_ms = 15000;
  const transcribe_status vst = transcribe_vad_run(
      m_vadSession, pcm.data() + span.start, int(span.end - span.start), &vp);
  if (vst != TRANSCRIBE_OK) {
    emit logMessage("VAD failed: " + statusText(vst));
    return !cancelRequested() || fail("Cancelled");
  }
  transcribe_vad_result vr;
  transcribe_vad_result_init(&vr);
  transcribe_vad_get_result(m_vadSession, &vr);

  transcribe_run_params partParams = rp;
  partParams.language = language.isEmpty() ? nullptr : language.constData();
  bool allClean = true;
  for (int i = 0; i < vr.n_segments; ++i) {
    transcribe_vad_segment seg;
    transcribe_vad_segment_init(&seg);
    if (transcribe_vad_get_segment(m_vadSession, i, &seg) != TRANSCRIBE_OK)
      continue;
    const AudioSpan part{span.start + seg.start_sample,
                         span.start + seg.end_sample};
    if (part.end <= part.start)
      continue;
    bool loop = false;
    if (!runPart(pcm, part, partParams, useWords, &loop))
      return false;
    if (loop)
      allClean = false; // Drop this part: its text is only the loop.
    else
      collect(part.start, useWords, out);
  }
  *complete = allClean;
  return true;
}

bool TranscriptionEngine::ensureVad() {
  if (m_vadSession)
    return true;
  if (m_vadUnavailable)
    return false;
  // transcribe.cpp loads a model from a file only, so copy the model from
  // the resources of the app into a temporary folder.
  m_vadDir = std::make_unique<QTemporaryDir>();
  const QString path = m_vadDir->filePath("silero-vad.gguf");
  if (!m_vadDir->isValid() || !QFile::copy(vadModelResource(), path)) {
    emit logMessage("ERROR: the VAD model is missing from the app. Repeated "
                    "pieces keep their missing words.");
    m_vadUnavailable = true;
    return false;
  }
  transcribe_model_load_params lp;
  transcribe_model_load_params_init(&lp);
  lp.backend = TRANSCRIBE_BACKEND_CPU; // Silero is small; the CPU is fast.
  const QByteArray p = path.toUtf8();
  transcribe_status st = transcribe_model_load_file(p.constData(), &lp, &m_vadModel);
  if (st == TRANSCRIBE_OK)
    st = transcribe_vad_session_init(m_vadModel, nullptr, &m_vadSession);
  if (st != TRANSCRIBE_OK) {
    emit logMessage("ERROR: could not load the VAD model: " + statusText(st));
    freeVad();
    m_vadUnavailable = true;
    return false;
  }
  transcribe_vad_set_abort_callback(m_vadSession, abortCallback, this);
  return true;
}

void TranscriptionEngine::freeVad() {
  transcribe_vad_session_free(m_vadSession);
  m_vadSession = nullptr;
  transcribe_model_free(m_vadModel);
  m_vadModel = nullptr;
}

QString TranscriptionEngine::vadModelResource() {
  return QStringLiteral(":/vad/silero-vad.gguf");
}

void TranscriptionEngine::cancel() { m_cancelled = true; }

QStringList TranscriptionEngine::discoverModels(const QString &modelsDir) {
  QStringList models;
  QDirIterator it(modelsDir, {"*.gguf"}, QDir::Files);
  while (it.hasNext())
    models.append(it.next());
  return models;
}

QString TranscriptionEngine::userModelsDir() {
  // e.g. ~/Library/Application Support/SubtitleGeneratorAI/models,
  // ~/.local/share/SubtitleGeneratorAI/models, %LOCALAPPDATA%/SubtitleGeneratorAI/models
  return QStandardPaths::writableLocation(
             QStandardPaths::GenericDataLocation) +
         "/" + QCoreApplication::applicationName() + "/models";
}

QString TranscriptionEngine::bundledModelsDir() {
  return QCoreApplication::applicationDirPath() + "/models";
}

QStringList TranscriptionEngine::discoverModels() {
  QStringList models;
  QSet<QString> seen;
  for (const QString &dir : {userModelsDir(), bundledModelsDir()}) {
    for (const QString &m : discoverModels(dir)) {
      const QString name = QFileInfo(m).fileName();
      if (!seen.contains(name)) {
        seen.insert(name);
        models.append(m);
      }
    }
  }
  return models;
}

QStringList TranscriptionEngine::discoverLegacyModels() {
  QStringList models;
  for (const QString &dir : {userModelsDir(), bundledModelsDir()}) {
    QDirIterator it(dir, {"*.bin"}, QDir::Files);
    while (it.hasNext())
      models.append(it.next());
  }
  return models;
}

QString TranscriptionEngine::modelTier(const QString &modelPath) {
  QString name = QFileInfo(modelPath).baseName().toLower();
  if (name.contains("cohere"))
    return name.contains("nano") ? "Fast" : "Accurate";
  if (name.contains("tiny"))
    return "Fast";
  if (name.contains("base"))
    return "Fast";
  if (name.contains("small"))
    return "Balanced";
  if (name.contains("medium"))
    return "Accurate";
  if (name.contains("large"))
    return "Accurate";
  return "Unknown";
}
