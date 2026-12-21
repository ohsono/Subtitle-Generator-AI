// Unit tests for AudioPieces: the cut of long audio into pieces, and the
// check for text that a model repeated.
#include "core/AudioPieces.h"
#include <QRandomGenerator>
#include <QtTest>
#include <vector>

class TstAudioPieces : public QObject {
  Q_OBJECT
private slots:
  void emptyAudioHasNoPieces();
  void shortAudioIsOnePiece();
  void piecesCoverAllAudio();
  void cutIsAtTheQuietPoint();
  void silenceIsCutAtTheStartOfTheSearch();
  void loopIsFound();
  void normalTextIsNotALoop();
};

static std::vector<float> noise(qint64 n) {
  std::vector<float> pcm(n);
  QRandomGenerator rng(42);
  for (float &s : pcm)
    s = float(rng.generateDouble() * 0.6 - 0.3);
  return pcm;
}

void TstAudioPieces::emptyAudioHasNoPieces() {
  QVERIFY(AudioPieces::split(nullptr, 0).isEmpty());
}

void TstAudioPieces::shortAudioIsOnePiece() {
  const std::vector<float> pcm = noise(15 * 16000); // Exactly 15 s.
  const QList<AudioSpan> spans = AudioPieces::split(pcm.data(), qint64(pcm.size()));
  QCOMPARE(spans.size(), 1);
  QCOMPARE(spans[0].start, 0);
  QCOMPARE(spans[0].end, qint64(pcm.size()));
}

void TstAudioPieces::piecesCoverAllAudio() {
  const std::vector<float> pcm = noise(100 * 16000 + 123);
  const QList<AudioSpan> spans = AudioPieces::split(pcm.data(), qint64(pcm.size()));
  QVERIFY(spans.size() >= 7); // 100 s in pieces of at most 15 s.
  QCOMPARE(spans.first().start, 0);
  QCOMPARE(spans.last().end, qint64(pcm.size()));
  for (int i = 0; i < spans.size(); ++i) {
    QVERIFY(spans[i].end > spans[i].start);
    QVERIFY(spans[i].end - spans[i].start <= 15 * 16000);
    if (i > 0)
      QCOMPARE(spans[i].start, spans[i - 1].end); // No gap, no overlap.
  }
}

void TstAudioPieces::cutIsAtTheQuietPoint() {
  // 30 s of noise with 0.3 s of silence at 13.0 s, which is in the last 3 s
  // of the first piece.
  std::vector<float> pcm = noise(30 * 16000);
  const qint64 quietStart = 13 * 16000;
  for (qint64 i = quietStart; i < quietStart + 4800; ++i)
    pcm[i] = 0.0f;
  const QList<AudioSpan> spans = AudioPieces::split(pcm.data(), qint64(pcm.size()));
  QVERIFY(spans.size() >= 2);
  QVERIFY2(spans[0].end >= quietStart && spans[0].end < quietStart + 4800,
           qPrintable(QString::number(spans[0].end)));
}

void TstAudioPieces::silenceIsCutAtTheStartOfTheSearch() {
  // All windows are equal, so the first window of the search wins: 12 s.
  const std::vector<float> pcm(40 * 16000, 0.0f);
  const QList<AudioSpan> spans = AudioPieces::split(pcm.data(), qint64(pcm.size()));
  QCOMPARE(spans[0].end, 12 * 16000);
}

void TstAudioPieces::loopIsFound() {
  QVERIFY(AudioPieces::isLoop(QString::fromUtf8("あっ").repeated(30)));
  // Spaces do not count.
  QVERIFY(AudioPieces::isLoop(QString("the ").repeated(20)));
  // A loop after normal text.
  QVERIFY(AudioPieces::isLoop(QString::fromUtf8("今日は") +
                              QString::fromUtf8("ん").repeated(60)));
  QCOMPARE(AudioPieces::repeatedLength(QString("ab").repeated(10)), 20);
}

void TstAudioPieces::normalTextIsNotALoop() {
  QVERIFY(!AudioPieces::isLoop(QString::fromUtf8(
      "今日はとても良い天気です。公園で散歩をしました。")));
  QVERIFY(!AudioPieces::isLoop(
      "Good morning. The weather today is sunny and warm."));
  // A short repeat is normal speech: 8 times "no" is 16 characters.
  QVERIFY(!AudioPieces::isLoop(QString("no ").repeated(8)));
  QCOMPARE(AudioPieces::repeatedLength("abc"), 0);
}

QTEST_APPLESS_MAIN(TstAudioPieces)
#include "tst_audiopieces.moc"
