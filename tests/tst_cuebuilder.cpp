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

// A width model for tests: a Latin character is 1 unit, a CJK character is
// 2 units, and a line has a maximum of 20 units.
CueLimits widthLimits() {
  CueLimits l = splitOnly();
  l.textWidth = [](const QString &line) {
    double w = 0;
    for (QChar c : line)
      w += c.unicode() >= 0x3000 ? 2 : 1;
    return w;
  };
  l.maxLineWidth = 20;
  return l;
}

// True if each cue has 1 or 2 lines, and each line fits the width.
bool allLinesFit(const QList<TranscriptSegment> &cues, const CueLimits &l) {
  for (const auto &c : cues) {
    const QStringList lines = c.text.split('\n');
    if (lines.size() > 2)
      return false;
    for (const QString &line : lines)
      if (l.textWidth(line) > l.maxLineWidth)
        return false;
  }
  return true;
}

// True if the cues follow each other with no gap and keep the full time.
bool timesAreContinuous(const QList<TranscriptSegment> &cues, qint64 start,
                        qint64 end) {
  if (cues.isEmpty() || cues.first().startMs != start || cues.last().endMs != end)
    return false;
  for (int i = 0; i < cues.size(); ++i) {
    if (cues[i].index != i + 1 || cues[i].startMs >= cues[i].endMs)
      return false;
    if (i > 0 && cues[i].startMs != cues[i - 1].endMs)
      return false;
  }
  return true;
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

  // --- Width limits (SubtitleLayout gives the real width function) ---

  void widthLimitSplitsCjkCueEarlierThan42Chars() {
    // 30 CJK characters: 60 units, more than 2 lines of 20 units.
    const QString text(30, QChar(0x6F22));
    const CueLimits l = widthLimits();
    auto cues = buildCues({w(0, 6000, text)}, l);
    QCOMPARE(flat(cues), text);
    QVERIFY(cues.size() >= 2);
    QVERIFY(allLinesFit(cues, l));
  }

  void widthLimitWrapsLatinCue() {
    const CueLimits l = widthLimits();
    auto cues = buildCues({w(0, 500, "one two three"), w(500, 1000, "four five six.")}, l);
    QVERIFY(allLinesFit(cues, l));
    QCOMPARE(flat(cues).remove(' '), QString("onetwothreefourfivesix."));
  }

  void fitCuesKeepsACueThatFits() {
    const QList<TranscriptSegment> in{{1, 100, 900, "Short line."}};
    const auto out = fitCues(in);
    QCOMPARE(out.size(), 1);
    QCOMPARE(out[0].text, QString("Short line."));
    QCOMPARE(out[0].startMs, qint64(100));
  }

  void fitCuesSplitsLongWhisperSegment() {
    // A Whisper segment has no line limit. 3 sentences of 40 characters.
    const QString text =
        "The weather today is sunny and warm now. Many people walk along the "
        "river after lunch. Children play football in the green park.";
    const QList<TranscriptSegment> in{{1, 1000, 13000, text}};
    const auto out = fitCues(in, splitOnly());
    QVERIFY(out.size() >= 2);
    QVERIFY(timesAreContinuous(out, 1000, 13000));
    for (const auto &c : out)
      for (const auto &line : c.text.split('\n'))
        QVERIFY2(line.size() <= 42, qPrintable(line));
    QCOMPARE(flat(out).remove(' '), QString(text).remove(' '));
  }

  void fitCuesUsesTheWidth() {
    const CueLimits l = widthLimits();
    const QString text = QString::fromUtf8(
        "今日はとても良い天気です。午後は川の近くを散歩しました。図書館で本を読みました。");
    const auto out = fitCues({{1, 0, 9000, text}}, l);
    QVERIFY(out.size() >= 2);
    QVERIFY(allLinesFit(out, l));
    QVERIFY(timesAreContinuous(out, 0, 9000));
    QCOMPARE(flat(out), text);
  }

  void fitCuesIgnoresOldLineBreaks() {
    // A translation can keep the old line break. fitCues wraps again.
    const auto out = fitCues({{1, 0, 2000, "Good\nmorning to all"}});
    QCOMPARE(out.size(), 1);
    QCOMPARE(out[0].text, QString("Good morning to all"));
  }

  void fitCuesKeepsAWordThatCannotFit() {
    // A word wider than a line becomes its own cue, and nothing is lost.
    const CueLimits l = widthLimits();
    const QString text = "a " + QString(30, 'x') + " b";
    const auto out = fitCues({{1, 0, 3000, text}}, l);
    QCOMPARE(flat(out).remove(' '), QString(text).remove(' '));
    QVERIFY(timesAreContinuous(out, 0, 3000));
  }

  void shortCueStaysOnOneLine() {
    auto cues = buildCues({w(0, 100, "Short"), w(100, 200, "line")});
    QCOMPARE(cues.size(), 1);
    QVERIFY(!cues[0].text.contains('\n'));
  }

  // The box "Wrap text to fit the frame": a CJK character is 2 units, and a
  // line has a maximum of maxLineUnits.
  void lineUnitsCountCjkAsTwo() {
    QCOMPARE(lineUnits("abc"), 3);
    QCOMPARE(lineUnits(QString::fromUtf8("今日は")), 6);
    QCOMPARE(lineUnits(QString::fromUtf8("안녕")), 4); // Hangul is wide too.
    QCOMPARE(lineUnits(QString::fromUtf8("OK、はい")), 2 + 2 + 4);
  }

  void lineUnitsWrapACjkCue() {
    // 40 kana: 80 units, so 2 lines of at most 42 units.
    CueLimits l;
    l.maxLineUnits = 42;
    const QString text = QString::fromUtf8("あいうえおかきくけこ").repeated(4);
    const auto out = fitCues({{1, 0, 4000, text}}, l);
    QCOMPARE(out.size(), 1);
    const QStringList lines = out[0].text.split('\n');
    QCOMPARE(lines.size(), 2);
    for (const QString &line : lines)
      QVERIFY2(lineUnits(line) <= 42, qPrintable(line));
    QCOMPARE(flat(out), text);
  }

  void lineUnitsSplitALongCjkCue() {
    CueLimits l;
    l.maxLineUnits = 42;
    const QString text = QString::fromUtf8(
        "今日はとても良い天気です。午後は川の近くを散歩しました。図書館で本を読"
        "みました。夜は家族と一緒に晩ご飯を食べました。");
    const auto out = fitCues({{1, 0, 12000, text}}, l);
    QVERIFY(out.size() >= 2);
    QVERIFY(timesAreContinuous(out, 0, 12000));
    for (const auto &c : out) {
      const QStringList lines = c.text.split('\n');
      QVERIFY(lines.size() <= 2);
      for (const QString &line : lines)
        QVERIFY2(lineUnits(line) <= 42, qPrintable(line));
    }
    QCOMPARE(flat(out), text);
  }

  void lineUnitsKeepALatinLine() {
    // 42 Latin characters are 42 units: one line.
    CueLimits l;
    l.maxLineUnits = 42;
    const QString text = "The weather today is sunny and warm, yes.";
    QCOMPARE(text.size(), 41);
    const auto out = fitCues({{1, 0, 3000, text}}, l);
    QCOMPARE(out.size(), 1);
    QCOMPARE(out[0].text, text);
  }

  void lineUnitsOffKeepsTheOldRule() {
    // 40 kana fit maxLineChars (42), so without maxLineUnits: one line.
    const QString text = QString::fromUtf8("あいうえおかきくけこ").repeated(4);
    const auto out = fitCues({{1, 0, 4000, text}});
    QCOMPARE(out.size(), 1);
    QCOMPARE(out[0].text, text);
  }

  void buildCuesUsesLineUnits() {
    // Cohere in ja mode gives one token for each character.
    CueLimits l = splitOnly();
    l.noSpaces = true;
    l.maxLineUnits = 42;
    const QString text = QString::fromUtf8("あいうえおかきくけこ").repeated(6);
    QList<TimedWord> words;
    for (int i = 0; i < text.size(); ++i)
      words.append(w(i * 100, i * 100 + 90, text.mid(i, 1)));
    const auto cues = buildCues(words, l);
    QVERIFY(cues.size() >= 2);
    for (const auto &c : cues) {
      const QStringList lines = c.text.split('\n');
      QVERIFY(lines.size() <= 2);
      for (const QString &line : lines)
        QVERIFY2(lineUnits(line) <= 42, qPrintable(line));
    }
    QCOMPARE(flat(cues), text);
  }
};

QTEST_APPLESS_MAIN(TestCueBuilder)
#include "tst_cuebuilder.moc"
