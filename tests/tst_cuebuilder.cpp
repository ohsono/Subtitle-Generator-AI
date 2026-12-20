#include "core/CueBuilder.h"
#include <QTest>

namespace {
TimedWord w(qint64 s, qint64 e, const QString &t) { return {s, e, t}; }

// Limits with no minimum duration, to test one split rule at a time.
CueLimits splitOnly() {
  CueLimits l;
  l.minDurationMs = 0;
  return l;
}

QString flat(const QList<TranscriptSegment> &cues) {
  QString all;
  for (const auto &c : cues)
    all += QString(c.text).remove('\n');
  return all;
}
} // namespace

class TestCueBuilder : public QObject {
  Q_OBJECT
private slots:
  void emptyInputGivesNoCues() { QVERIFY(buildCues({}).isEmpty()); }

  void wordsJoinWithSpacesAndKeepTimes() {
    auto cues = buildCues({w(100, 400, "Hello"), w(450, 900, "world")});
    QCOMPARE(cues.size(), 1);
    QCOMPARE(cues[0].index, 1);
    QCOMPARE(cues[0].startMs, qint64(100));
    QCOMPARE(cues[0].endMs, qint64(900));
    QCOMPARE(cues[0].text, QString("Hello world"));
  }

  void wordTextIsTrimmedAndEmptyWordsAreSkipped() {
    auto cues = buildCues({w(0, 100, " Hello "), w(100, 150, "  "),
                           w(150, 300, " there")});
    QCOMPARE(cues.size(), 1);
    QCOMPARE(cues[0].text, QString("Hello there"));
  }

  void pauseAtLimitStartsNewCue() {
    auto cues = buildCues({w(0, 400, "one"), w(1000, 1300, "two")}, splitOnly());
    QCOMPARE(cues.size(), 2);
    QCOMPARE(cues[0].text, QString("one"));
    QCOMPARE(cues[1].text, QString("two"));
    QCOMPARE(cues[1].index, 2);
    QCOMPARE(cues[1].startMs, qint64(1000));
  }

  void pauseBelowLimitKeepsCue() {
    auto cues = buildCues({w(0, 400, "one"), w(999, 1300, "two")}, splitOnly());
    QCOMPARE(cues.size(), 1);
  }

  void sentenceEndStartsNewCue() {
    auto cues = buildCues({w(0, 300, "Stop."), w(350, 600, "Go"),
                           w(650, 900, "now!"), w(950, 1200, "Why?"),
                           w(1250, 1500, "Yes")},
                          splitOnly());
    QCOMPARE(cues.size(), 4);
    QCOMPARE(cues[0].text, QString("Stop."));
    QCOMPARE(cues[1].text, QString("Go now!"));
    QCOMPARE(cues[2].text, QString("Why?"));
    QCOMPARE(cues[3].text, QString("Yes"));
  }

  void cueNeverPassesMaxChars() {
    QList<TimedWord> words;
    for (int i = 0; i < 30; ++i) // "word00 word01 ..." = 7 chars per word
      words.append(w(i * 100, i * 100 + 90, QString("word%1").arg(i, 2, 10, QChar('0'))));
    auto cues = buildCues(words);
    QVERIFY(cues.size() > 1);
    for (const auto &c : cues) {
      QString flat = c.text;
      flat.replace('\n', ' ');
      QVERIFY2(flat.size() <= 84, qPrintable(flat));
    }
  }

  void cueNeverPassesMaxDuration() {
    QList<TimedWord> words;
    for (int i = 0; i < 20; ++i) // 500 ms per word, no pauses
      words.append(w(i * 500, i * 500 + 500, "a"));
    auto cues = buildCues(words);
    QVERIFY(cues.size() > 1);
    for (const auto &c : cues)
      QVERIFY(c.endMs - c.startMs <= 6000);
  }

  void longWordAloneMakesOneCue() {
    const QString longWord(100, QChar('x'));
    auto cues = buildCues({w(0, 100, "a"), w(100, 200, longWord),
                           w(200, 300, "b")},
                          splitOnly());
    QCOMPARE(cues.size(), 3);
    QCOMPARE(cues[1].text, longWord);
  }

  void cjkJoinsWithoutSpaces() {
    auto cues = buildCues({w(0, 200, QString::fromUtf8("今日")),
                           w(200, 400, QString::fromUtf8("は")),
                           w(400, 600, QString::fromUtf8("いい")),
                           w(600, 800, QString::fromUtf8("天気。"))});
    QCOMPARE(cues.size(), 1);
    QCOMPARE(cues[0].text, QString::fromUtf8("今日はいい天気。"));
  }

  void explicitJapaneseJoinsDigitTokensWithoutSpaces() {
    CueLimits lim;
    lim.noSpaces = true; // The caller sets this for zh and ja.
    auto cues = buildCues({w(0, 300, QString::fromUtf8("1")),
                           w(300, 600, QString::fromUtf8("月")),
                           w(600, 700, QString::fromUtf8("2")),
                           w(700, 900, QString::fromUtf8("1")),
                           w(900, 1200, QString::fromUtf8("日"))},
                          lim);
    QCOMPARE(cues.size(), 1);
    QCOMPARE(cues[0].text, QString::fromUtf8("1月21日"));
  }

  void koreanKeepsSpaces() {
    auto cues = buildCues({w(0, 300, QString::fromUtf8("안녕하세요")),
                           w(300, 600, QString::fromUtf8("여러분"))});
    QCOMPARE(cues.size(), 1);
    QCOMPARE(cues[0].text, QString::fromUtf8("안녕하세요 여러분"));
  }

  void punctuationWordHasNoSpaceBefore() {
    auto cues = buildCues({w(0, 300, "Well"), w(300, 320, ","),
                           w(350, 600, "yes")});
    QCOMPARE(cues.size(), 1);
    QCOMPARE(cues[0].text, QString("Well, yes"));
  }

  void longCueSplitsIntoTwoLinesNearMiddle() {
    // 11 words of 5 chars = 65 chars on one line.
    QList<TimedWord> words;
    for (int i = 0; i < 11; ++i)
      words.append(w(i * 100, i * 100 + 90, "abcde"));
    auto cues = buildCues(words);
    QCOMPARE(cues.size(), 1);
    const QStringList lines = cues[0].text.split('\n');
    QCOMPARE(lines.size(), 2);
    for (const auto &l : lines)
      QVERIFY2(l.size() <= 42, qPrintable(l));
    QVERIFY(qAbs(lines[0].size() - lines[1].size()) <= 6);
  }

  void cueMustFitTwoLinesNotOnlyMaxChars() {
    // A real cue: 83 chars (under 84), but no space splits it into 2 lines
    // of 42 or less. The builder must start a new cue instead.
    const QStringList parts =
        QString("And much of what I stumbled into by following my curiosity "
                "and intuition turned out")
            .split(' ');
    QList<TimedWord> words;
    for (int i = 0; i < parts.size(); ++i)
      words.append(w(i * 100, i * 100 + 90, parts[i]));
    auto cues = buildCues(words);
    QVERIFY(cues.size() >= 2);
    for (const auto &c : cues)
      for (const auto &l : c.text.split('\n'))
        QVERIFY2(l.size() <= 42, qPrintable(l));
  }

  // Item 3: a cue shorter than 1 s joins the next cue if the result fits.
  void shortCueJoinsNextWhenItFits() {
    auto cues = buildCues({w(14530, 14800, "and,"), w(14800, 15110, "uh,"),
                           w(15720, 16000, "this"), w(16000, 16300, "is"),
                           w(16300, 16600, "the"), w(16600, 18630, "closest")});
    QCOMPARE(cues.size(), 1);
    QCOMPARE(cues[0].text, QString("and, uh, this is the closest"));
    QCOMPARE(cues[0].startMs, qint64(14530));
    QCOMPARE(cues[0].endMs, qint64(18630));
  }

  void shortCueStaysWhenJoinPassesMaxDuration() {
    auto cues = buildCues({w(19360, 20160, "short"),
                           w(20960, 26320, "next")});
    QCOMPARE(cues.size(), 2);
  }

  void shortCueStaysWhenJoinPassesTwoLines() {
    auto cues = buildCues({w(0, 500, "Short."),
                           w(600, 3000, QString(80, QChar('x')))});
    QCOMPARE(cues.size(), 2);
  }

  void lastShortCueStays() {
    auto cues = buildCues({w(0, 3000, "A long first cue."), w(3100, 3400, "End.")});
    QCOMPARE(cues.size(), 2);
    QCOMPARE(cues[1].text, QString("End."));
  }

  void joinedCuesAreNumberedInOrder() {
    auto cues = buildCues({w(0, 300, "Hi."), w(400, 2000, "How are you?"),
                           w(5000, 7000, "Fine, thanks.")});
    QCOMPARE(cues.size(), 2);
    QCOMPARE(cues[0].index, 1);
    QCOMPARE(cues[1].index, 2);
  }

  // Item 1: in auto mode Cohere can return a whole CJK sentence as 1 word.
  void longCjkWordSplitsAtPunctuation() {
    const QString sentence = QString::fromUtf8(
        "ペリー氏は、テキサスに戻って、今夜のコーカスの結果を見極めし、"
        "この選挙戦で自分が進むべき道があるかどうかを判断すると述べましたが、"
        "後に選挙戦に残り、1月21日のサウスカロライナ州の予備選に出馬すると述べました。");
    auto cues = buildCues({w(1120, 26320, sentence)});
    QVERIFY(cues.size() > 1);
    QCOMPARE(flat(cues), sentence); // No text is lost and no space is added.
    QCOMPARE(cues.first().startMs, qint64(1120));
    QCOMPARE(cues.last().endMs, qint64(26320));
    QVERIFY(cues[0].text.endsWith(QString::fromUtf8("、")));
    for (int i = 0; i < cues.size(); ++i) {
      for (const auto &l : cues[i].text.split('\n'))
        QVERIFY2(l.size() <= 42, qPrintable(l));
      QVERIFY(cues[i].startMs < cues[i].endMs);
      if (i > 0)
        QVERIFY(cues[i].startMs >= cues[i - 1].endMs);
    }
  }

  void longCjkWordWithoutPunctuationSplitsAt42() {
    const QString text(100, QChar(0x6F22)); // 100 x "漢"
    auto cues = buildCues({w(0, 10000, text)}, splitOnly());
    QCOMPARE(flat(cues), text);
    for (const auto &c : cues)
      for (const auto &l : c.text.split('\n'))
        QVERIFY(l.size() <= 42);
    // Times are in proportion to the characters: 42 of 100 chars = 4200 ms.
    QCOMPARE(cues[0].startMs, qint64(0));
    QCOMPARE(cues.last().endMs, qint64(10000));
  }

  void shortCueStaysOnOneLine() {
    auto cues = buildCues({w(0, 100, "Short"), w(100, 200, "line")});
    QCOMPARE(cues.size(), 1);
    QVERIFY(!cues[0].text.contains('\n'));
  }
};

QTEST_APPLESS_MAIN(TestCueBuilder)
#include "tst_cuebuilder.moc"
