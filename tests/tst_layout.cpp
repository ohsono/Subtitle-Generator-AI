// Unit tests for SubtitleLayout: line limits from the video size and the
// font. They run with QT_QPA_PLATFORM=offscreen.
#include "core/SubtitleLayout.h"
#include <QFontDatabase>
#include <QtTest>

class TstLayout : public QObject {
  Q_OBJECT
private slots:
  void sameAspectGivesSameWidth();
  void narrowVideoGivesShorterLines();
  void invalidSizeUsesFullHd();
  void biggerFontGivesWiderText();
  void cjkIsWiderThanLatin();
  void outlineAddsWidth();
};

static double width(const CueLimits &l, const QString &s) {
  return l.textWidth(s);
}

void TstLayout::sameAspectGivesSameWidth() {
  // Glyphs scale with the height, so only the aspect ratio counts.
  const CueLimits a = SubtitleLayout::limitsForVideo({1920, 1080}, "Arial", 24, 1);
  const CueLimits b = SubtitleLayout::limitsForVideo({1280, 720}, "Arial", 24, 1);
  QVERIFY(a.textWidth);
  QVERIFY(qAbs(a.maxLineWidth - b.maxLineWidth) < 0.01);
}

void TstLayout::narrowVideoGivesShorterLines() {
  const CueLimits wide = SubtitleLayout::limitsForVideo({1920, 1080}, "Arial", 24, 1);
  const CueLimits square = SubtitleLayout::limitsForVideo({640, 480}, "Arial", 24, 1);
  const CueLimits portrait = SubtitleLayout::limitsForVideo({1080, 1920}, "Arial", 24, 1);
  QVERIFY(square.maxLineWidth < wide.maxLineWidth);
  QVERIFY(portrait.maxLineWidth < square.maxLineWidth);
}

void TstLayout::invalidSizeUsesFullHd() {
  const CueLimits a = SubtitleLayout::limitsForVideo({}, "Arial", 24, 1);
  const CueLimits b = SubtitleLayout::limitsForVideo({1920, 1080}, "Arial", 24, 1);
  QVERIFY(qAbs(a.maxLineWidth - b.maxLineWidth) < 0.01);
}

void TstLayout::biggerFontGivesWiderText() {
  const CueLimits small = SubtitleLayout::limitsForVideo({1920, 1080}, "Arial", 12, 0);
  const CueLimits big = SubtitleLayout::limitsForVideo({1920, 1080}, "Arial", 36, 0);
  const QString s = "The weather today is sunny and warm";
  QVERIFY(width(big, s) > 2.5 * width(small, s));
}

void TstLayout::cjkIsWiderThanLatin() {
  // Without a Japanese font, Qt measures empty boxes, not the glyphs.
  if (QFontDatabase::families(QFontDatabase::Japanese).isEmpty())
    QSKIP("No installed font has Japanese glyphs (on Linux: fonts-noto-cjk)");
  const CueLimits l = SubtitleLayout::limitsForVideo({1920, 1080}, "Arial", 24, 0);
  // 10 Japanese characters take more width than 10 Latin letters.
  QVERIFY(width(l, QString::fromUtf8("今日はとても良い天気で")) >
          1.3 * width(l, "abcdefghij"));
}

void TstLayout::outlineAddsWidth() {
  const CueLimits thin = SubtitleLayout::limitsForVideo({1920, 1080}, "Arial", 24, 0);
  const CueLimits thick = SubtitleLayout::limitsForVideo({1920, 1080}, "Arial", 24, 4);
  QVERIFY(qAbs(width(thick, "abc") - width(thin, "abc") - 8.0) < 0.01);
}

QTEST_MAIN(TstLayout)
#include "tst_layout.moc"
