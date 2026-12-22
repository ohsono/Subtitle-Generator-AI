// Unit tests for LlmTranslator against a fake OpenAI-compatible server.
// No network access and no real LLM server are necessary.
#include "FakeTranslateServer.h"
#include "core/LlmTranslator.h"
#include <QJsonArray>
#include <QTimer>
#include <atomic>
#include <QtTest>

using Request = FakeTranslateServer::Request;
using Reply = FakeTranslateServer::Reply;

class TstLlmTranslation : public QObject {
  Q_OBJECT
private slots:
  void sendsChatCompletionRequest();
  void translatesEveryCueAndKeepsTimes();
  void sendsBatchesWithContext();
  void missingIdIsSentAgain();
  void badJsonIsSentAgain();
  void jsonInCodeFenceIsAccepted();
  void cueThatStaysUntranslatedFails();
  void httpErrorStopsAtOnce();
  void unauthorizedGivesKeyHint();
  void requestWithNoAnswerTimesOut();
  void thinkingOffIsSentOnlyWhenSet();
  void autoSourceHasNoLanguageName();
  void emptyCueIsNotSent();
  void logHasNoSubtitleText();
  void countsRequestsAndTokens();
  void checkServerFindsModel();
  void checkServerFailsForUnknownModel();
  void checkServerFailsWithoutModel();
  void checkServerFailsWhenRefused();
  void checkServerGivesKeyHint();
  void languageNameOfCode();
  void cancelStopsBetweenBatches();
  void cancelStopsRequestInFlight();
};

static QList<TranscriptSegment> cues(int n, const QString &prefix = "src") {
  QList<TranscriptSegment> out;
  for (int i = 0; i < n; ++i)
    out.append({i + 1, i * 1000, i * 1000 + 900, QString("%1 %2").arg(prefix).arg(i + 1)});
  return out;
}

static Reply chatReply(const QString &content) {
  Reply rep;
  QJsonObject msg{{"role", "assistant"}, {"content", content}};
  rep.body["choices"] =
      QJsonArray{QJsonObject{{"message", msg}, {"finish_reason", "stop"}}};
  rep.body["usage"] =
      QJsonObject{{"prompt_tokens", 100}, {"completion_tokens", 40}};
  return rep;
}

// The JSON object that the translator sent as the user message.
static QJsonObject payload(const Request &r) {
  const QJsonArray msgs = r.body.value("messages").toArray();
  return QJsonDocument::fromJson(
             msgs.last().toObject().value("content").toString().toUtf8())
      .object();
}

static QString systemPrompt(const Request &r) {
  return r.body.value("messages").toArray().first().toObject()
      .value("content").toString();
}

// Translates each cue to "EN:<text>". skip(id) drops an ID from the reply.
static Reply translateAll(const Request &r,
                          std::function<bool(const QString &)> skip = {}) {
  const QJsonObject in = payload(r).value("cues").toObject();
  QJsonObject out;
  for (auto it = in.begin(); it != in.end(); ++it)
    if (!skip || !skip(it.key()))
      out[it.key()] = "EN:" + it.value().toString();
  return chatReply(QJsonDocument(out).toJson(QJsonDocument::Compact));
}

static Reply models(const QStringList &ids) {
  Reply rep;
  QJsonArray data;
  for (const QString &id : ids)
    data.append(QJsonObject{{"id", id}, {"object", "model"}});
  rep.body["object"] = "list";
  rep.body["data"] = data;
  return rep;
}

// A translator that uses the fake server, with the model "test-model".
static void setUp(LlmTranslator &t, const FakeTranslateServer &s) {
  t.setEndpoint(s.url() + "/v1");
  t.setModel("test-model");
}

void TstLlmTranslation::sendsChatCompletionRequest() {
  FakeTranslateServer server;
  server.handler = [](const Request &r) { return translateAll(r); };
  LlmTranslator t;
  setUp(t, server);
  t.setApiKey("secret-key");
  auto segs = cues(2);
  QVERIFY2(t.translate(segs, "ja", "en"), qPrintable(t.lastError()));
  QCOMPARE(server.requests.size(), 1);
  const Request &r = server.requests[0];
  QCOMPARE(r.method, QByteArray("POST"));
  QCOMPARE(r.path, QByteArray("/v1/chat/completions"));
  QCOMPARE(r.headers.value("authorization"), QByteArray("Bearer secret-key"));
  QCOMPARE(r.body.value("model").toString(), QString("test-model"));
  QCOMPARE(r.body.value("response_format").toObject().value("type").toString(),
           QString("json_object"));
  QVERIFY(systemPrompt(r).contains("Japanese"));
  QVERIFY(systemPrompt(r).contains("English"));
  const QJsonObject p = payload(r);
  QCOMPARE(p.value("cues").toObject().value("1").toString(), QString("src 1"));
  QCOMPARE(p.value("cues").toObject().value("2").toString(), QString("src 2"));
  QVERIFY(p.value("context").toArray().isEmpty());
}

void TstLlmTranslation::translatesEveryCueAndKeepsTimes() {
  FakeTranslateServer server;
  server.handler = [](const Request &r) { return translateAll(r); };
  LlmTranslator t;
  setUp(t, server);
  auto segs = cues(3);
  QVERIFY2(t.translate(segs, "ja", "en"), qPrintable(t.lastError()));
  QCOMPARE(segs.size(), 3);
  QCOMPARE(segs[0].text, QString("EN:src 1"));
  QCOMPARE(segs[2].text, QString("EN:src 3"));
  QCOMPARE(segs[1].startMs, qint64(1000));
  QCOMPARE(segs[1].endMs, qint64(1900));
  QCOMPARE(segs[1].index, 2);
}

void TstLlmTranslation::sendsBatchesWithContext() {
  FakeTranslateServer server;
  server.handler = [](const Request &r) { return translateAll(r); };
  LlmTranslator t;
  setUp(t, server);
  const int n = LlmTranslator::kBatchSize + 5;
  auto segs = cues(n);
  QVERIFY2(t.translate(segs, "ja", "en"), qPrintable(t.lastError()));
  QCOMPARE(server.requests.size(), 2);
  const QJsonObject second = payload(server.requests[1]);
  const QJsonObject c = second.value("cues").toObject();
  QCOMPARE(c.size(), 5);
  QVERIFY(c.contains(QString::number(LlmTranslator::kBatchSize + 1)));
  QVERIFY(c.contains(QString::number(n)));
  // The context is the source text of the cues before the batch.
  const QJsonArray ctx = second.value("context").toArray();
  QCOMPARE(ctx.size(), LlmTranslator::kContextSize);
  QCOMPARE(ctx.last().toString(),
           QString("src %1").arg(LlmTranslator::kBatchSize));
  QCOMPARE(segs[n - 1].text, QString("EN:src %1").arg(n));
}

void TstLlmTranslation::missingIdIsSentAgain() {
  FakeTranslateServer server;
  int calls = 0;
  server.handler = [&calls](const Request &r) {
    ++calls;
    return translateAll(r, [&](const QString &id) { return calls == 1 && id == "2"; });
  };
  LlmTranslator t;
  setUp(t, server);
  auto segs = cues(4);
  QVERIFY2(t.translate(segs, "ja", "en"), qPrintable(t.lastError()));
  QCOMPARE(server.requests.size(), 2);
  // The second request has only the missing cue.
  QCOMPARE(payload(server.requests[1]).value("cues").toObject().keys(),
           QStringList{"2"});
  QCOMPARE(segs[1].text, QString("EN:src 2"));
  QCOMPARE(t.stats().retries, 1);
}

void TstLlmTranslation::badJsonIsSentAgain() {
  FakeTranslateServer server;
  int calls = 0;
  server.handler = [&calls](const Request &r) {
    return ++calls == 1 ? chatReply("not json {") : translateAll(r);
  };
  LlmTranslator t;
  setUp(t, server);
  auto segs = cues(4);
  QVERIFY2(t.translate(segs, "ja", "en"), qPrintable(t.lastError()));
  // 1 bad reply, then the 4 cues again in 2 halves.
  QCOMPARE(server.requests.size(), 3);
  for (int i = 0; i < 4; ++i)
    QCOMPARE(segs[i].text, QString("EN:src %1").arg(i + 1));
}

void TstLlmTranslation::jsonInCodeFenceIsAccepted() {
  FakeTranslateServer server;
  server.handler = [](const Request &) {
    return chatReply("```json\n{\"1\": \"Hello.\"}\n```");
  };
  LlmTranslator t;
  setUp(t, server);
  auto segs = cues(1);
  QVERIFY2(t.translate(segs, "ja", "en"), qPrintable(t.lastError()));
  QCOMPARE(server.requests.size(), 1);
  QCOMPARE(segs[0].text, QString("Hello."));
}

void TstLlmTranslation::cueThatStaysUntranslatedFails() {
  FakeTranslateServer server;
  server.handler = [](const Request &r) {
    return translateAll(r, [](const QString &id) { return id == "2"; });
  };
  LlmTranslator t;
  setUp(t, server);
  auto segs = cues(3);
  QVERIFY(!t.translate(segs, "ja", "en"));
  QVERIFY2(t.lastError().contains("1 of 3"), qPrintable(t.lastError()));
  QCOMPARE(t.stats().untranslated, 1);
  QCOMPARE(segs.size(), 3);
  QCOMPARE(segs[0].text, QString("EN:src 1"));
  QCOMPARE(segs[1].text, QString("src 2"));
  QCOMPARE(segs[2].text, QString("EN:src 3"));
}

void TstLlmTranslation::httpErrorStopsAtOnce() {
  FakeTranslateServer server;
  server.handler = [](const Request &) {
    Reply rep;
    rep.status = 500;
    rep.body["error"] = QJsonObject{{"message", "engine dead"}};
    return rep;
  };
  LlmTranslator t;
  setUp(t, server);
  auto segs = cues(LlmTranslator::kBatchSize * 2);
  QVERIFY(!t.translate(segs, "ja", "en"));
  QCOMPARE(server.requests.size(), 1);
  QVERIFY2(t.lastError().contains("engine dead"), qPrintable(t.lastError()));
  QCOMPARE(segs[0].text, QString("src 1"));
}

void TstLlmTranslation::unauthorizedGivesKeyHint() {
  FakeTranslateServer server;
  server.handler = [](const Request &) {
    Reply rep;
    rep.status = 401;
    return rep;
  };
  LlmTranslator t;
  setUp(t, server);
  auto segs = cues(1);
  QVERIFY(!t.translate(segs, "ja", "en"));
  QVERIFY2(t.lastError().contains("API key"), qPrintable(t.lastError()));
}

void TstLlmTranslation::requestWithNoAnswerTimesOut() {
  FakeTranslateServer server;
  server.handler = [](const Request &) {
    Reply rep;
    rep.noReply = true;
    return rep;
  };
  LlmTranslator t;
  setUp(t, server);
  t.setTimeoutMs(300);
  auto segs = cues(1);
  QElapsedTimer timer;
  timer.start();
  QVERIFY(!t.translate(segs, "ja", "en"));
  QVERIFY(timer.elapsed() < 5000);
  QVERIFY2(t.lastError().contains("No answer"), qPrintable(t.lastError()));
}

void TstLlmTranslation::thinkingOffIsSentOnlyWhenSet() {
  FakeTranslateServer server;
  server.handler = [](const Request &r) { return translateAll(r); };
  LlmTranslator t;
  setUp(t, server);
  auto segs = cues(1);
  QVERIFY(t.translate(segs, "ja", "en"));
  QVERIFY(!server.requests[0].body.contains("chat_template_kwargs"));
  t.setThinkingOff(true);
  segs = cues(1);
  QVERIFY(t.translate(segs, "ja", "en"));
  const QJsonObject kw =
      server.requests[1].body.value("chat_template_kwargs").toObject();
  QVERIFY(kw.contains("enable_thinking"));
  QCOMPARE(kw.value("enable_thinking").toBool(true), false);
}

void TstLlmTranslation::autoSourceHasNoLanguageName() {
  FakeTranslateServer server;
  server.handler = [](const Request &r) { return translateAll(r); };
  LlmTranslator t;
  setUp(t, server);
  auto segs = cues(1);
  QVERIFY(t.translate(segs, "auto", "fr"));
  const QString sys = systemPrompt(server.requests[0]);
  QVERIFY2(!sys.contains("auto"), qPrintable(sys));
  QVERIFY(sys.contains("French"));
}

void TstLlmTranslation::emptyCueIsNotSent() {
  FakeTranslateServer server;
  server.handler = [](const Request &r) { return translateAll(r); };
  LlmTranslator t;
  setUp(t, server);
  auto segs = cues(3);
  segs[1].text = "  ";
  QVERIFY2(t.translate(segs, "ja", "en"), qPrintable(t.lastError()));
  QCOMPARE(payload(server.requests[0]).value("cues").toObject().keys(),
           (QStringList{"1", "3"}));
  QCOMPARE(segs[1].text, QString("  "));
  QCOMPARE(segs[2].text, QString("EN:src 3"));
}

void TstLlmTranslation::logHasNoSubtitleText() {
  FakeTranslateServer server;
  int calls = 0;
  server.handler = [&calls](const Request &r) {
    return ++calls == 1 ? chatReply("not json") : translateAll(r);
  };
  LlmTranslator t;
  setUp(t, server);
  QStringList log;
  connect(&t, &LlmTranslator::logMessage, [&log](const QString &m) { log << m; });
  auto segs = cues(3, "private");
  QVERIFY(t.translate(segs, "ja", "en"));
  QVERIFY(!log.isEmpty());
  for (const QString &line : std::as_const(log))
    QVERIFY2(!line.contains("private"), qPrintable(line));
}

void TstLlmTranslation::countsRequestsAndTokens() {
  FakeTranslateServer server;
  server.handler = [](const Request &r) { return translateAll(r); };
  LlmTranslator t;
  setUp(t, server);
  QList<int> percents;
  connect(&t, &LlmTranslator::progress, [&percents](int p) { percents << p; });
  auto segs = cues(LlmTranslator::kBatchSize + 1);
  QVERIFY(t.translate(segs, "ja", "en"));
  QCOMPARE(t.stats().requests, 2);
  QCOMPARE(t.stats().promptTokens, qint64(200));
  QCOMPARE(t.stats().completionTokens, qint64(80));
  QCOMPARE(t.stats().untranslated, 0);
  QVERIFY(!percents.isEmpty());
  QCOMPARE(percents.last(), 100);
}

void TstLlmTranslation::checkServerFindsModel() {
  FakeTranslateServer server;
  server.handler = [](const Request &) { return models({"a", "test-model"}); };
  LlmTranslator t;
  setUp(t, server);
  t.setApiKey("secret-key");
  QVERIFY2(t.checkServer(), qPrintable(t.lastError()));
  QCOMPARE(server.requests.size(), 1);
  QCOMPARE(server.requests[0].method, QByteArray("GET"));
  QCOMPARE(server.requests[0].path, QByteArray("/v1/models"));
  QCOMPARE(server.requests[0].headers.value("authorization"),
           QByteArray("Bearer secret-key"));
}

void TstLlmTranslation::checkServerFailsForUnknownModel() {
  FakeTranslateServer server;
  server.handler = [](const Request &) { return models({"other-model"}); };
  LlmTranslator t;
  setUp(t, server);
  QVERIFY(!t.checkServer());
  QVERIFY2(t.lastError().contains("test-model"), qPrintable(t.lastError()));
  QVERIFY2(t.lastError().contains("other-model"), qPrintable(t.lastError()));
}

void TstLlmTranslation::checkServerFailsWithoutModel() {
  FakeTranslateServer server;
  server.handler = [](const Request &) { return models({"a"}); };
  LlmTranslator t;
  t.setEndpoint(server.url() + "/v1");
  QVERIFY(!t.checkServer());
  QVERIFY2(t.lastError().contains("model"), qPrintable(t.lastError()));
  QCOMPARE(server.requests.size(), 0);
}

void TstLlmTranslation::checkServerFailsWhenRefused() {
  quint16 port = 0;
  {
    FakeTranslateServer closed; // Take a free port, then close it.
    port = QUrl(closed.url()).port();
  }
  LlmTranslator t;
  t.setEndpoint(QString("http://127.0.0.1:%1/v1/").arg(port));
  t.setModel("test-model");
  QVERIFY(!t.checkServer());
  QVERIFY2(t.lastError().contains("Cannot use the LLM server"),
           qPrintable(t.lastError()));
}

void TstLlmTranslation::checkServerGivesKeyHint() {
  FakeTranslateServer server;
  server.handler = [](const Request &) {
    Reply rep;
    rep.status = 401;
    return rep;
  };
  LlmTranslator t;
  setUp(t, server);
  QVERIFY(!t.checkServer());
  QVERIFY2(t.lastError().contains("API key"), qPrintable(t.lastError()));
}

void TstLlmTranslation::languageNameOfCode() {
  QCOMPARE(LlmTranslator::languageName("ja"), QString("Japanese"));
  QCOMPARE(LlmTranslator::languageName("en"), QString("English"));
  QCOMPARE(LlmTranslator::languageName("auto"), QString());
  QCOMPARE(LlmTranslator::languageName("xx"), QString());
}

void TstLlmTranslation::cancelStopsBetweenBatches() {
  FakeTranslateServer server;
  server.handler = [](const Request &r) { return translateAll(r); };
  LlmTranslator t;
  setUp(t, server);
  bool stop = false;
  t.setCancelCheck([&stop] { return stop; });
  // The user stops the job after the first batch.
  connect(&t, &LlmTranslator::progress, [&stop](int) { stop = true; });
  auto segs = cues(LlmTranslator::kBatchSize * 3);
  QVERIFY(!t.translate(segs, "ja", "en"));
  QCOMPARE(server.requests.size(), 1);
  QCOMPARE(t.lastError(), QString("Cancelled"));
  QCOMPARE(segs[0].text, QString("EN:src 1"));
  QCOMPARE(segs[LlmTranslator::kBatchSize].text,
           QString("src %1").arg(LlmTranslator::kBatchSize + 1));
}

void TstLlmTranslation::cancelStopsRequestInFlight() {
  FakeTranslateServer server;
  server.handler = [](const Request &) {
    Reply rep;
    rep.noReply = true;
    return rep;
  };
  LlmTranslator t;
  setUp(t, server);
  t.setTimeoutMs(30000);
  std::atomic<bool> stop{false};
  t.setCancelCheck([&stop] { return stop.load(); });
  QTimer::singleShot(200, [&stop] { stop = true; });
  QElapsedTimer timer;
  timer.start();
  auto segs = cues(2);
  QVERIFY(!t.translate(segs, "ja", "en"));
  QVERIFY2(timer.elapsed() < 3000, qPrintable(QString::number(timer.elapsed())));
  QCOMPARE(t.lastError(), QString("Cancelled"));
  QCOMPARE(segs[0].text, QString("src 1"));
}

QTEST_GUILESS_MAIN(TstLlmTranslation)
#include "tst_llmtranslation.moc"
