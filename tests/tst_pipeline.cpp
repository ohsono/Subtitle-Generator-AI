// Pipeline tests: real jobs through BatchProcessor and ProcessingWorker, with
// real models and ffmpeg. Set these environment variables:
//   SGA_TEST_MODEL_DIR  folder with whisper-tiny-Q8_0.gguf and
//                       cohere-transcribe-2.0-nano-Q8_0.gguf
//   SGA_TEST_AUDIO      a speech file of tests/data/speech.txt (CI makes it
//                       with espeak-ng)
// A test skips when its model or the audio is missing.
#include "FakeTranslateServer.h"
#include "core/FfmpegLocator.h"
#include "core/MediaProbe.h"
#include "core/SubtitleLayout.h"
#include "core/TranscriptionEngine.h"
#include "pipeline/BatchProcessor.h"
#include "pipeline/JobQueue.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

namespace {

const char *kWhisperTiny = "whisper-tiny-Q8_0.gguf";
const char *kNano = "cohere-transcribe-2.0-nano-Q8_0.gguf";
// Words of tests/data/speech.txt. The espeak-ng voice is robotic, so a test
// asks for only half of them.
const QStringList kKeywords = {"morning", "weather", "sunny", "river",
                               "football", "park",   "library", "evening",
                               "city",    "listening"};
const int kTimeoutMs = 300000;

struct Cue {
  qint64 startMs = 0, endMs = 0;
  QStringList lines;
};

qint64 parseTime(const QString &t) {
  // HH:MM:SS,mmm
  const QStringList hms = t.left(8).split(':');
  return ((hms[0].toLongLong() * 60 + hms[1].toLongLong()) * 60 +
          hms[2].toLongLong()) * 1000 + t.mid(9, 3).toLongLong();
}

QList<Cue> readSrt(const QString &path, QString *error) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
    *error = "cannot open " + path;
    return {};
  }
  static const QRegularExpression timeLine(
      R"(^(\d\d:\d\d:\d\d,\d\d\d) --> (\d\d:\d\d:\d\d,\d\d\d)$)");
  QList<Cue> cues;
  const QStringList blocks = QString::fromUtf8(f.readAll())
                                 .replace("\r\n", "\n")
                                 .split("\n\n", Qt::SkipEmptyParts);
  for (const QString &block : blocks) {
    const QStringList lines = block.trimmed().split('\n');
    if (lines.size() < 3) {
      *error = "short block: " + block;
      return {};
    }
    const auto m = timeLine.match(lines[1]);
    if (!m.hasMatch()) {
      *error = "bad time line: " + lines[1];
      return {};
    }
    Cue c;
    c.startMs = parseTime(m.captured(1));
    c.endMs = parseTime(m.captured(2));
    c.lines = lines.mid(2);
    cues.append(c);
  }
  return cues;
}

QString allText(const QList<Cue> &cues) {
  QString all;
  for (const Cue &c : cues)
    all += c.lines.join(' ').toLower() + ' ';
  return all;
}

QStringList words(const QString &text) {
  static const QRegularExpression space("\\s+");
  return text.split(space, Qt::SkipEmptyParts);
}

int keywordHits(const QList<Cue> &cues) {
  const QString all = allText(cues);
  int hits = 0;
  for (const QString &k : kKeywords)
    hits += all.contains(k) ? 1 : 0;
  return hits;
}

// Records the signals of one BatchProcessor.
struct Recorder {
  QList<int> started;
  QMap<int, QString> result; // "finished", "failed: ..." or "cancelled"
  QMap<int, QString> warning;
  QList<QPair<int, QString>> progress; // Percent and stage of each update.
  int completions = 0;

  explicit Recorder(BatchProcessor &bp) {
    QObject::connect(&bp, &BatchProcessor::jobStarted,
                     [this](int id, const QString &) { started.append(id); });
    QObject::connect(&bp, &BatchProcessor::jobFinished,
                     [this](int id, const QString &) { result[id] = "finished"; });
    QObject::connect(&bp, &BatchProcessor::jobFailed,
                     [this](int id, const QString &e) { result[id] = "failed: " + e; });
    QObject::connect(&bp, &BatchProcessor::jobProgress,
                     [this](int, int p, const QString &stage) {
                       progress.append({p, stage});
                     });
    QObject::connect(&bp, &BatchProcessor::jobWarning,
                     [this](int id, const QString &w) { warning[id] = w; });
    QObject::connect(&bp, &BatchProcessor::jobCancelled,
                     [this](int id) { result[id] = "cancelled"; });
    QObject::connect(&bp, &BatchProcessor::allJobsCompleted,
                     [this] { completions++; });
  }
};

} // namespace

// Job::s_idCounter comes from ProcessingWorker.cpp, which this test links.

class TstPipeline : public QObject {
  Q_OBJECT
private slots:
  void init();
  void whisperTinyTranscribes();
  void nanoTranscribesWithCueRules();
  void nanoRetriesWithVad();
  void stopRunningJob();
  void tempAudioIsRemoved();
  void stopQueuedJob();
  void stopAllThenNewBatchRuns();
  void pauseHoldsQueueUntilResume();
  void stopAllWhilePaused();
  void translationInJob();
  void translationFailureKeepsSrt();
  void llmTranslationInJob();
  void llmUnknownModelFailsBeforeTranscription();
  void stopDuringTranslation();
  void translationShowsProgress();
  void hardSubtitlesOrClearError();
  void whisperTranslatesToEnglish();
  void whisperMethodNeedsWhisperModel();
  void whisperMethodNeedsEnglishTarget();
  void missingServerFailsBeforeTranscription();
  void videoSizeIsRead();
  void linesFitASmallVideo();

private:
  QString model(const char *file);
  QString makeVideo();
  QList<Job> makeJobs(int n, const QString &modelPath);
  void checkSrt(const QString &path, bool cueRules);

  QString m_audio;
  QTemporaryDir m_out;
};

void TstPipeline::init() {
  m_audio = qEnvironmentVariable("SGA_TEST_AUDIO");
  if (m_audio.isEmpty() || !QFile::exists(m_audio))
    QSKIP("SGA_TEST_AUDIO is not set or the file is missing");
  QVERIFY(m_out.isValid());
}

QString TstPipeline::model(const char *file) {
  const QString path =
      qEnvironmentVariable("SGA_TEST_MODEL_DIR") + "/" + QString(file);
  return QFile::exists(path) ? path : QString();
}

QList<Job> TstPipeline::makeJobs(int n, const QString &modelPath) {
  QList<Job> jobs;
  for (int i = 0; i < n; ++i) {
    Job j;
    j.inputPath = m_audio;
    j.outputDirectory = m_out.path();
    j.outputSrtPath = QString("%1/job_%2.srt").arg(m_out.path()).arg(j.id);
    j.modelPath = modelPath;
    j.sourceLanguage = "en";
    jobs.append(j);
  }
  return jobs;
}

void TstPipeline::checkSrt(const QString &path, bool cueRules) {
  QString error;
  const QList<Cue> cues = readSrt(path, &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QVERIFY(!cues.isEmpty());
  qint64 lastStart = -1;
  for (const Cue &c : cues) {
    QVERIFY2(c.startMs < c.endMs, qPrintable(c.lines.join(' ')));
    QVERIFY2(c.startMs >= lastStart, "cue times are not in order");
    lastStart = c.startMs;
    if (cueRules) {
      QVERIFY2(c.lines.size() <= 2, qPrintable(c.lines.join(" | ")));
      for (const QString &line : c.lines)
        QVERIFY2(line.size() <= 42, qPrintable(line));
    }
  }
  const int hits = keywordHits(cues);
  QVERIFY2(hits * 2 >= kKeywords.size(),
           qPrintable(QString("only %1 of %2 keywords in: %3")
                          .arg(hits)
                          .arg(kKeywords.size())
                          .arg(allText(cues))));
}

void TstPipeline::whisperTinyTranscribes() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  const QList<Job> jobs = makeJobs(1, m);
  q.enqueue(jobs[0]);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(jobs[0].id), QString("finished"));
  // Whisper gives its own segments, so the cue line rules do not apply.
  checkSrt(jobs[0].outputSrtPath, false);
}

void TstPipeline::nanoTranscribesWithCueRules() {
  const QString m = model(kNano);
  if (m.isEmpty())
    QSKIP("cohere-transcribe-2.0-nano model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  const QList<Job> jobs = makeJobs(1, m);
  q.enqueue(jobs[0]);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(jobs[0].id), QString("finished"));
  // Cohere gives words, and CueBuilder makes the cues.
  checkSrt(jobs[0].outputSrtPath, true);
}

void TstPipeline::nanoRetriesWithVad() {
  // Cohere loops only on some audio, so the test forces the retry for each
  // piece. The words must stay, in order, and the warning must count them.
  const QString m = model(kNano);
  if (m.isEmpty())
    QSKIP("cohere-transcribe-2.0-nano model is missing");
  QVERIFY(QFile::exists(TranscriptionEngine::vadModelResource()));
  const QString wav = m_out.path() + "/vad.wav";
  QProcess p;
  p.start(FfmpegLocator::ffmpegPath(),
          {"-hide_banner", "-y", "-i", m_audio, "-ac", "1", "-ar", "16000",
           "-c:a", "pcm_s16le", wav});
  QVERIFY(p.waitForFinished(60000) && p.exitCode() == 0);

  TranscriptionEngine engine;
  engine.setAlwaysRetryWithVad(true);
  QStringList log;
  connect(&engine, &TranscriptionEngine::logMessage,
          [&log](const QString &msg) { log << msg; });
  QVERIFY(engine.loadModel(m));
  QList<TranscriptSegment> segments;
  QVERIFY2(engine.transcribe(wav, segments, "en"), qPrintable(engine.lastError()));
  QVERIFY(!segments.isEmpty());

  const QString warning = engine.lastWarning();
  static const QRegularExpression counts("^(\\d+) of (\\d+) parts repeated");
  const QRegularExpressionMatch match = counts.match(warning);
  QVERIFY2(match.hasMatch(), qPrintable(warning));
  QCOMPARE(match.captured(1), match.captured(2)); // Each piece was retried.
  QVERIFY2(!log.filter("VAD model is missing").size(), qPrintable(log.join('\n')));

  QList<Cue> cues;
  qint64 lastStart = -1;
  for (const TranscriptSegment &s : segments) {
    QVERIFY(s.startMs < s.endMs);
    QVERIFY2(s.startMs >= lastStart, "cue times are not in order");
    lastStart = s.startMs;
    Cue c;
    c.lines = {s.text};
    cues << c;
  }
  const int hits = keywordHits(cues);
  QVERIFY2(hits * 2 >= kKeywords.size(), qPrintable(allText(cues)));
}

void TstPipeline::stopRunningJob() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  const QList<Job> jobs = makeJobs(2, m);
  const int first = jobs[0].id;
  // jobStarted comes before the worker starts, so the stop is certain to
  // arrive while the job runs.
  QObject::connect(&bp, &BatchProcessor::jobStarted, &bp,
                   [&bp, first](int id) { if (id == first) bp.cancelJob(id); });
  for (const Job &j : jobs)
    q.enqueue(j);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(first), QString("cancelled"));
  QCOMPARE(r.result.value(jobs[1].id), QString("finished"));
  QVERIFY(!QFile::exists(jobs[0].outputSrtPath));
}

// The worker writes the audio to a temporary WAV file. The file must not
// stay after a job that finishes or a job that the user stops.
void TstPipeline::tempAudioIsRemoved() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  const QList<Job> jobs = makeJobs(2, m);
  const int stopped = jobs[0].id;
  // Stop the first job when its transcription starts, after the extraction.
  QObject::connect(&bp, &BatchProcessor::jobProgress, &bp,
                   [&bp, stopped](int id, int, const QString &stage) {
                     if (id == stopped && stage.startsWith("Transcribing"))
                       bp.cancelJob(id);
                   });
  for (const Job &j : jobs)
    q.enqueue(j);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(stopped), QString("cancelled"));
  QCOMPARE(r.result.value(jobs[1].id), QString("finished"));
  const QString dir =
      QStandardPaths::writableLocation(QStandardPaths::TempLocation) +
      "/SubtitleGeneratorAI";
  for (const Job &j : jobs) {
    const QString wav = QString("%1/job_%2.wav").arg(dir).arg(j.id);
    QVERIFY2(!QFile::exists(wav), qPrintable(wav));
  }
}

void TstPipeline::stopQueuedJob() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  const QList<Job> jobs = makeJobs(2, m);
  for (const Job &j : jobs)
    q.enqueue(j);
  bp.start(1);
  bp.cancelJob(jobs[1].id); // Job 2 waits in the queue now.
  QCOMPARE(r.result.value(jobs[1].id), QString("cancelled"));
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(jobs[0].id), QString("finished"));
  QVERIFY(!r.started.contains(jobs[1].id));
}

void TstPipeline::stopAllThenNewBatchRuns() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  const QList<Job> jobs = makeJobs(3, m);
  auto conn = QObject::connect(&bp, &BatchProcessor::jobStarted, &bp,
                               [&bp] { bp.cancel(); });
  for (const Job &j : jobs)
    q.enqueue(j);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QObject::disconnect(conn);
  for (const Job &j : jobs)
    QCOMPARE(r.result.value(j.id), QString("cancelled"));
  QCOMPARE(r.started.size(), 1);

  // The same queue and processor must run a new batch, as in the app.
  const QList<Job> next = makeJobs(1, m);
  q.enqueue(next[0]);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 2, kTimeoutMs);
  QCOMPARE(r.result.value(next[0].id), QString("finished"));
}

void TstPipeline::pauseHoldsQueueUntilResume() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  const QList<Job> jobs = makeJobs(2, m);
  for (const Job &j : jobs)
    q.enqueue(j);
  bp.start(1); // Job 1 starts now.
  bp.pause();
  QTRY_COMPARE_WITH_TIMEOUT(r.result.value(jobs[0].id), QString("finished"),
                            kTimeoutMs);
  // The old queue froze the UI thread here, so qWait did not return.
  QTest::qWait(1000);
  QVERIFY(!r.started.contains(jobs[1].id));
  QCOMPARE(r.completions, 0);
  bp.resume();
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(jobs[1].id), QString("finished"));
}

void TstPipeline::stopAllWhilePaused() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  const QList<Job> jobs = makeJobs(2, m);
  for (const Job &j : jobs)
    q.enqueue(j);
  bp.start(1);
  bp.pause();
  QTRY_COMPARE_WITH_TIMEOUT(r.result.value(jobs[0].id), QString("finished"),
                            kTimeoutMs);
  bp.cancel(); // No job runs now, so the batch must end at once.
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, 5000);
  QCOMPARE(r.result.value(jobs[1].id), QString("cancelled"));
  QVERIFY(!bp.isPaused());
}

QString TstPipeline::makeVideo() {
  // Hard subtitles need a video stream, so put the test audio on a black
  // picture.
  const QString video = m_out.path() + "/video.mp4";
  if (QFile::exists(video))
    return video;
  QProcess p;
  p.setProcessChannelMode(QProcess::MergedChannels);
  p.start(FfmpegLocator::ffmpegPath(),
          {"-hide_banner", "-y", "-f", "lavfi", "-i",
           "color=c=black:s=320x240:r=10", "-i", m_audio, "-shortest",
           "-c:v", "mpeg4", "-c:a", "aac", video});
  if (!p.waitForFinished(120000) || p.exitCode() != 0) {
    qWarning() << p.readAll();
    return QString();
  }
  return video;
}

void TstPipeline::translationInJob() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  FakeTranslateServer server;
  QVERIFY(server.isListening());
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  job.enableTranslation = true;
  job.targetLanguage = "es";
  job.translationEndpoint = server.url();
  q.enqueue(job);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(job.id), QString("finished"));
  QString error;
  const QList<Cue> cues = readSrt(job.outputSrtPath, &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QVERIFY(!cues.isEmpty());
  // First the server check, then one request for each segment.
  QVERIFY(server.requests.size() >= 2);
  QCOMPARE(server.requests[0].path, QByteArray("/languages"));
  QCOMPARE(server.requests[1].body.value("source").toString(), QString("en"));
  // The app translates first and then splits a long cue to fit the video.
  // So a cue can be a part of a segment. The words must be the same as the
  // translated texts, in the same sequence.
  QString sent;
  for (int i = 1; i < server.requests.size(); ++i)
    sent += "[es] " + server.requests[i].body.value("q").toString() + ' ';
  QCOMPARE(words(allText(cues)), words(sent.toLower()));
  QVERIFY(cues.size() >= server.requests.size() - 1);
}

void TstPipeline::translationFailureKeepsSrt() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  FakeTranslateServer server;
  // The server answers the check at the start, then fails each request.
  server.handler = [](const FakeTranslateServer::Request &r) {
    FakeTranslateServer::Reply rep;
    if (r.path == "/languages")
      return rep;
    rep.status = 500;
    rep.body["error"] = "server is down";
    return rep;
  };
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  job.enableTranslation = true;
  job.targetLanguage = "es";
  job.translationEndpoint = server.url();
  q.enqueue(job);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  const QString result = r.result.value(job.id);
  QVERIFY2(result.startsWith("failed: Translation failed"), qPrintable(result));
  QVERIFY2(result.contains("server is down"), qPrintable(result));
  // The untranslated subtitles stay.
  checkSrt(job.outputSrtPath, false);
}

// The cues (ID to text) in the user message of a chat request.
static QJsonObject chatCues(const FakeTranslateServer::Request &r) {
  const QJsonArray msgs = r.body.value("messages").toArray();
  return QJsonDocument::fromJson(
             msgs.last().toObject().value("content").toString().toUtf8())
      .object()
      .value("cues")
      .toObject();
}

// A fake OpenAI-compatible server. GET /v1/models lists the models, and a
// chat request gets "[fr] <text>" for each cue.
static FakeTranslateServer::Reply fakeLlm(const FakeTranslateServer::Request &r,
                                          const QStringList &models) {
  FakeTranslateServer::Reply rep;
  if (r.path == "/v1/models") {
    QJsonArray data;
    for (const QString &m : models)
      data.append(QJsonObject{{"id", m}});
    rep.body["data"] = data;
    return rep;
  }
  const QJsonObject cues = chatCues(r);
  QJsonObject out;
  for (auto it = cues.begin(); it != cues.end(); ++it)
    out[it.key()] = "[fr] " + it.value().toString();
  const QJsonObject msg{
      {"role", "assistant"},
      {"content", QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact))}};
  rep.body["choices"] = QJsonArray{QJsonObject{{"message", msg}}};
  return rep;
}

void TstPipeline::llmTranslationInJob() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  FakeTranslateServer server;
  server.handler = [](const FakeTranslateServer::Request &r) {
    return fakeLlm(r, {"test-model"});
  };
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  job.enableTranslation = true;
  job.targetLanguage = "fr";
  job.translationMethod = TranslationMethod::LlmServer;
  job.translationEndpoint = server.url() + "/v1";
  job.llmModel = "test-model";
  job.llmApiKey = "test-key";
  q.enqueue(job);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(job.id), QString("finished"));
  // First the server check, then the chat requests.
  QVERIFY(server.requests.size() >= 2);
  QCOMPARE(server.requests[0].path, QByteArray("/v1/models"));
  const auto &chat = server.requests[1];
  QCOMPARE(chat.path, QByteArray("/v1/chat/completions"));
  QCOMPARE(chat.headers.value("authorization"), QByteArray("Bearer test-key"));
  QVERIFY(chat.body.contains("chat_template_kwargs")); // On by default.
  // The SRT has the translated words of all cues, in the same sequence.
  QString sent;
  for (int i = 1; i < server.requests.size(); ++i) {
    const QJsonObject cues = chatCues(server.requests[i]);
    QList<int> ids;
    for (const QString &k : cues.keys())
      ids << k.toInt();
    std::sort(ids.begin(), ids.end());
    for (int id : ids)
      sent += "[fr] " + cues.value(QString::number(id)).toString() + ' ';
  }
  QString error;
  const QList<Cue> cues = readSrt(job.outputSrtPath, &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QVERIFY(!cues.isEmpty());
  QCOMPARE(words(allText(cues)), words(sent.toLower()));
}

void TstPipeline::llmUnknownModelFailsBeforeTranscription() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  FakeTranslateServer server;
  server.handler = [](const FakeTranslateServer::Request &r) {
    return fakeLlm(r, {"other-model"});
  };
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  job.enableTranslation = true;
  job.targetLanguage = "fr";
  job.translationMethod = TranslationMethod::LlmServer;
  job.translationEndpoint = server.url() + "/v1";
  job.llmModel = "test-model";
  q.enqueue(job);
  QElapsedTimer t;
  t.start();
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, 10000);
  const QString result = r.result.value(job.id);
  QVERIFY2(result.contains("has no model"), qPrintable(result));
  QCOMPARE(server.requests.size(), 1); // Only the check.
  QVERIFY(!QFile::exists(job.outputSrtPath)); // No transcription ran.
  QVERIFY(t.elapsed() < 5000);
}

void TstPipeline::stopDuringTranslation() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  const int id = job.id;
  // The server never answers a chat request. The user stops the job while
  // the first request waits.
  FakeTranslateServer server;
  server.handler = [&bp, id](const FakeTranslateServer::Request &req) {
    if (req.path == "/v1/models")
      return fakeLlm(req, {"test-model"});
    bp.cancelJob(id);
    FakeTranslateServer::Reply rep;
    rep.noReply = true;
    return rep;
  };
  job.enableTranslation = true;
  job.targetLanguage = "fr";
  job.translationMethod = TranslationMethod::LlmServer;
  job.translationEndpoint = server.url() + "/v1";
  job.llmModel = "test-model";
  q.enqueue(job);
  bp.start(1);
  // The request timeout is 300 s. The stop must not wait for it.
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, 60000);
  QCOMPARE(r.result.value(id), QString("cancelled"));
  QVERIFY(!QFile::exists(job.outputSrtPath));
}

void TstPipeline::translationShowsProgress() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  FakeTranslateServer server;
  server.handler = [](const FakeTranslateServer::Request &r) {
    return fakeLlm(r, {"test-model"});
  };
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  job.enableTranslation = true;
  job.targetLanguage = "fr";
  job.translationMethod = TranslationMethod::LlmServer;
  job.translationEndpoint = server.url() + "/v1";
  job.llmModel = "test-model";
  q.enqueue(job);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(job.id), QString("finished"));
  // The end of the translation shows as 88 %, before "Writing SRT".
  QVERIFY(r.progress.contains(qMakePair(88, QString("Translating"))));
  int last = 0;
  for (const auto &p : std::as_const(r.progress)) {
    QVERIFY2(p.first >= last, qPrintable(p.second));
    last = p.first;
  }
}

void TstPipeline::hardSubtitlesOrClearError() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  if (FfmpegLocator::hasSubtitlesFilter()) {
    job.inputPath = makeVideo();
    QVERIFY(!job.inputPath.isEmpty());
  }
  job.embedSubtitles = true;
  job.outputVideoPath = m_out.path() + QString("/job_%1_subbed.mp4").arg(job.id);
  q.enqueue(job);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  const QString result = r.result.value(job.id);
  if (FfmpegLocator::hasSubtitlesFilter()) {
    QCOMPARE(result, QString("finished"));
    QVERIFY(QFileInfo(job.outputVideoPath).size() > 0);
  } else {
    // Without libass, the job makes the SRT and skips the embed. The SRT is
    // the main result, so the job finishes with the hint as a warning.
    QCOMPARE(result, QString("finished"));
    const QString warning = r.warning.value(job.id);
    QVERIFY2(warning.startsWith("Embed skipped"), qPrintable(warning));
    QVERIFY2(warning.contains("Embed Subs"), qPrintable(warning));
    QVERIFY(!QFile::exists(job.outputVideoPath));
    checkSrt(job.outputSrtPath, false);
  }
}

void TstPipeline::whisperTranslatesToEnglish() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  job.sourceLanguage = "auto";
  job.enableTranslation = true;
  job.targetLanguage = "en";
  job.translationMethod = TranslationMethod::WhisperToEnglish;
  job.translationEndpoint = "http://127.0.0.1:1"; // Must not be used.
  q.enqueue(job);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(job.id), QString("finished"));
  // The test audio is English, so the English output must hold the words.
  checkSrt(job.outputSrtPath, false);
}

void TstPipeline::whisperMethodNeedsWhisperModel() {
  const QString m = model(kNano);
  if (m.isEmpty())
    QSKIP("cohere-transcribe-2.0-nano model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  job.enableTranslation = true;
  job.targetLanguage = "en";
  job.translationMethod = TranslationMethod::WhisperToEnglish;
  q.enqueue(job);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  const QString result = r.result.value(job.id);
  QVERIFY2(result.contains("cannot translate speech"), qPrintable(result));
  QVERIFY(!QFile::exists(job.outputSrtPath));
}

void TstPipeline::whisperMethodNeedsEnglishTarget() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  job.enableTranslation = true;
  job.targetLanguage = "es";
  job.translationMethod = TranslationMethod::WhisperToEnglish;
  q.enqueue(job);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, 10000);
  const QString result = r.result.value(job.id);
  QVERIFY2(result.contains("only to English"), qPrintable(result));
  QVERIFY(!QFile::exists(job.outputSrtPath));
}

void TstPipeline::missingServerFailsBeforeTranscription() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  quint16 port = 0;
  {
    FakeTranslateServer closed; // Take a free port, then close it.
    port = QUrl(closed.url()).port();
  }
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  job.enableTranslation = true;
  job.targetLanguage = "es";
  job.translationEndpoint = QString("http://127.0.0.1:%1").arg(port);
  q.enqueue(job);
  QElapsedTimer t;
  t.start();
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, 10000);
  const QString result = r.result.value(job.id);
  QVERIFY2(result.contains("Cannot use the translation server"),
           qPrintable(result));
  QVERIFY(!QFile::exists(job.outputSrtPath)); // No transcription ran.
  QVERIFY(t.elapsed() < 5000);
}

void TstPipeline::videoSizeIsRead() {
  const QString video = makeVideo();
  QVERIFY(!video.isEmpty());
  QCOMPARE(MediaProbe::videoSize(video), QSize(320, 240));
  QVERIFY(!MediaProbe::videoSize(m_audio).isValid()); // Audio only.
}

void TstPipeline::linesFitASmallVideo() {
  const QString m = model(kWhisperTiny);
  if (m.isEmpty())
    QSKIP("whisper-tiny model is missing");
  JobQueue q;
  BatchProcessor bp(&q);
  Recorder r(bp);
  Job job = makeJobs(1, m)[0];
  job.inputPath = makeVideo(); // 320 x 240, 4:3
  QVERIFY(!job.inputPath.isEmpty());
  job.fontSize = 30; // Large: about 16 Latin characters for each line.
  q.enqueue(job);
  bp.start(1);
  QTRY_COMPARE_WITH_TIMEOUT(r.completions, 1, kTimeoutMs);
  QCOMPARE(r.result.value(job.id), QString("finished"));

  const CueLimits limits = SubtitleLayout::limitsForVideo(
      {320, 240}, job.fontName, job.fontSize, job.outlineThickness);
  QString error;
  const QList<Cue> cues = readSrt(job.outputSrtPath, &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  // Whisper gives 6 segments for this audio. They must split to fit.
  QVERIFY2(cues.size() > 6, qPrintable(QString::number(cues.size())));
  for (const Cue &c : cues) {
    QVERIFY2(c.lines.size() <= 2, qPrintable(c.lines.join(" | ")));
    for (const QString &line : c.lines)
      QVERIFY2(limits.textWidth(line) <= limits.maxLineWidth,
               qPrintable(QString("%1 (width %2 > %3)")
                              .arg(line)
                              .arg(limits.textWidth(line))
                              .arg(limits.maxLineWidth)));
  }
  checkSrt(job.outputSrtPath, false); // Times in order, words kept.
}

QTEST_MAIN(TstPipeline)
#include "tst_pipeline.moc"
