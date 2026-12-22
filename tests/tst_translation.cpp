// Unit tests for TranslationEngine against a fake LibreTranslate server.
// No network access and no real translation server are necessary.
#include "FakeTranslateServer.h"
#include "core/TranslationEngine.h"
#include <QTimer>
#include <QtTest>
#include <atomic>

class TstTranslation : public QObject {
  Q_OBJECT
private slots:
  void sendsLibreTranslateRequest();
  void replacesTextOfEachCue();
  void emptySourceIsSentAsAuto();
  void apiKeyIsSentAsBearer();
  void trailingSlashInEndpointIsRemoved();
  void errorStopsAndKeepsOtherCues();
  void refusedConnectionGivesError();
  void airPlayReceiverGivesHint();
  void requestWithNoAnswerTimesOut();
  void checkServerAsksForLanguages();
  void checkServerFailsWhenRefused();
  void checkServerFailsOnHttpError();
  void cancelStopsBetweenCues();
  void cancelStopsRequestInFlight();
};

static QList<TranscriptSegment> cues(const QStringList &texts) {
  QList<TranscriptSegment> out;
  for (int i = 0; i < texts.size(); ++i)
    out.append({i + 1, i * 1000, i * 1000 + 900, texts[i]});
  return out;
}

void TstTranslation::sendsLibreTranslateRequest() {
  FakeTranslateServer server;
  QVERIFY(server.isListening());
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  auto segs = cues({"Good morning."});
  QVERIFY(engine.translate(segs, "en", "es"));
  QCOMPARE(server.requests.size(), 1);
  const auto &r = server.requests[0];
  QCOMPARE(r.method, QByteArray("POST"));
  QCOMPARE(r.path, QByteArray("/translate"));
  QVERIFY(r.headers.value("content-type").startsWith("application/json"));
  QCOMPARE(r.body.value("q").toString(), QString("Good morning."));
  QCOMPARE(r.body.value("source").toString(), QString("en"));
  QCOMPARE(r.body.value("target").toString(), QString("es"));
  QCOMPARE(r.body.value("format").toString(), QString("text"));
  QVERIFY(!r.headers.contains("authorization"));
}

void TstTranslation::replacesTextOfEachCue() {
  FakeTranslateServer server;
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  auto segs = cues({"One.", "Two.", "Three."});
  QVERIFY(engine.translate(segs, "en", "ja"));
  QCOMPARE(server.requests.size(), 3);
  QCOMPARE(segs[0].text, QString("[ja] One."));
  QCOMPARE(segs[2].text, QString("[ja] Three."));
  // Times and numbers do not change.
  QCOMPARE(segs[1].startMs, qint64(1000));
  QCOMPARE(segs[1].index, 2);
}

void TstTranslation::emptySourceIsSentAsAuto() {
  FakeTranslateServer server;
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  auto segs = cues({"Hello."});
  QVERIFY(engine.translate(segs, "", "fr"));
  QCOMPARE(server.requests[0].body.value("source").toString(), QString("auto"));
}

void TstTranslation::apiKeyIsSentAsBearer() {
  FakeTranslateServer server;
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  engine.setApiKey("secret-key");
  auto segs = cues({"Hello."});
  QVERIFY(engine.translate(segs, "en", "de"));
  QCOMPARE(server.requests[0].headers.value("authorization"),
           QByteArray("Bearer secret-key"));
}

void TstTranslation::trailingSlashInEndpointIsRemoved() {
  FakeTranslateServer server;
  TranslationEngine engine;
  engine.setEndpoint(server.url() + "//");
  auto segs = cues({"Hello."});
  QVERIFY(engine.translate(segs, "en", "de"));
  QCOMPARE(server.requests[0].path, QByteArray("/translate"));
}

void TstTranslation::errorStopsAndKeepsOtherCues() {
  FakeTranslateServer server;
  int n = 0;
  server.handler = [&n](const FakeTranslateServer::Request &r) {
    FakeTranslateServer::Reply rep;
    if (++n == 2) {
      rep.status = 400;
      rep.body["error"] = "xx is not supported";
    } else {
      rep.body["translatedText"] = "T:" + r.body.value("q").toString();
    }
    return rep;
  };
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  auto segs = cues({"One.", "Two.", "Three."});
  QVERIFY(!engine.translate(segs, "en", "xx"));
  QVERIFY2(engine.lastError().contains("xx is not supported"),
           qPrintable(engine.lastError()));
  // The engine stops at the first error. It sends no third request.
  QCOMPARE(server.requests.size(), 2);
  QCOMPARE(segs[0].text, QString("T:One."));
  QCOMPARE(segs[1].text, QString("Two."));
  QCOMPARE(segs[2].text, QString("Three."));
}

void TstTranslation::refusedConnectionGivesError() {
  quint16 port = 0;
  {
    FakeTranslateServer closed; // Take a free port, then close it.
    port = QUrl(closed.url()).port();
  }
  TranslationEngine engine;
  engine.setEndpoint(QString("http://127.0.0.1:%1").arg(port));
  auto segs = cues({"Hello."});
  QVERIFY(!engine.translate(segs, "en", "es"));
  QVERIFY(!engine.lastError().isEmpty());
  QCOMPARE(segs[0].text, QString("Hello."));
}

void TstTranslation::airPlayReceiverGivesHint() {
  FakeTranslateServer server;
  server.handler = [](const FakeTranslateServer::Request &) {
    FakeTranslateServer::Reply rep;
    rep.status = 403;
    rep.serverHeader = "AirTunes/860.7.1";
    return rep;
  };
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  auto segs = cues({"Hello."});
  QVERIFY(!engine.translate(segs, "en", "es"));
  QVERIFY2(engine.lastError().contains("AirPlay"), qPrintable(engine.lastError()));
}

void TstTranslation::requestWithNoAnswerTimesOut() {
  FakeTranslateServer server;
  server.handler = [](const FakeTranslateServer::Request &) {
    FakeTranslateServer::Reply rep;
    rep.noReply = true;
    return rep;
  };
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  engine.setTimeoutMs(300);
  auto segs = cues({"Hello."});
  QElapsedTimer t;
  t.start();
  QVERIFY(!engine.translate(segs, "en", "es"));
  QVERIFY(t.elapsed() < 5000);
  QVERIFY2(engine.lastError().contains("No answer"), qPrintable(engine.lastError()));
}

void TstTranslation::checkServerAsksForLanguages() {
  FakeTranslateServer server;
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  QVERIFY2(engine.checkServer(), qPrintable(engine.lastError()));
  QCOMPARE(server.requests.size(), 1);
  QCOMPARE(server.requests[0].method, QByteArray("GET"));
  QCOMPARE(server.requests[0].path, QByteArray("/languages"));
}

void TstTranslation::checkServerFailsWhenRefused() {
  quint16 port = 0;
  {
    FakeTranslateServer closed;
    port = QUrl(closed.url()).port();
  }
  TranslationEngine engine;
  engine.setEndpoint(QString("http://127.0.0.1:%1").arg(port));
  QVERIFY(!engine.checkServer());
  QVERIFY2(engine.lastError().contains("libretranslate --port 5001"),
           qPrintable(engine.lastError()));
}

void TstTranslation::checkServerFailsOnHttpError() {
  FakeTranslateServer server;
  server.handler = [](const FakeTranslateServer::Request &) {
    FakeTranslateServer::Reply rep;
    rep.status = 404;
    return rep;
  };
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  QVERIFY(!engine.checkServer());
  QVERIFY(!engine.lastError().isEmpty());
}

void TstTranslation::cancelStopsBetweenCues() {
  FakeTranslateServer server;
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  bool stop = false;
  engine.setCancelCheck([&stop] { return stop; });
  // The user stops the job after the first cue.
  connect(&engine, &TranslationEngine::progress, [&stop](int) { stop = true; });
  auto segs = cues({"One.", "Two.", "Three."});
  QVERIFY(!engine.translate(segs, "en", "es"));
  QCOMPARE(server.requests.size(), 1);
  QCOMPARE(engine.lastError(), QString("Cancelled"));
  QCOMPARE(segs[0].text, QString("[es] One."));
  QCOMPARE(segs[1].text, QString("Two."));
}

void TstTranslation::cancelStopsRequestInFlight() {
  FakeTranslateServer server;
  server.handler = [](const FakeTranslateServer::Request &) {
    FakeTranslateServer::Reply rep;
    rep.noReply = true;
    return rep;
  };
  TranslationEngine engine;
  engine.setEndpoint(server.url());
  engine.setTimeoutMs(30000);
  std::atomic<bool> stop{false};
  engine.setCancelCheck([&stop] { return stop.load(); });
  QTimer::singleShot(200, [&stop] { stop = true; });
  QElapsedTimer t;
  t.start();
  auto segs = cues({"Hello."});
  QVERIFY(!engine.translate(segs, "en", "es"));
  QVERIFY2(t.elapsed() < 3000, qPrintable(QString::number(t.elapsed())));
  QCOMPARE(engine.lastError(), QString("Cancelled"));
}

QTEST_GUILESS_MAIN(TstTranslation)
#include "tst_translation.moc"
