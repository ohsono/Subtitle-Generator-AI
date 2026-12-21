#include "CueBuilder.h"

namespace {

// Han, Hiragana, Katakana, CJK symbols and full-width forms. Hangul is not
// in this set, because Korean puts spaces between words.
bool isCjk(QChar c) {
  const ushort u = c.unicode();
  return (u >= 0x3000 && u <= 0x30FF) || (u >= 0x3400 && u <= 0x4DBF) ||
         (u >= 0x4E00 && u <= 0x9FFF) || (u >= 0xF900 && u <= 0xFAFF) ||
         (u >= 0xFF00 && u <= 0xFFEF);
}

// Punctuation that must not start a line (Japanese kinsoku rule, and the
// same rule for Latin text).
bool isClosingPunctuation(QChar c) {
  static const QString closing =
      QString::fromUtf8("、。，．！？：；）」』】〕〉》…ー・,.!?:;)]}%");
  return closing.contains(c);
}

// A good place to end a piece of a long cue: after this character.
bool isBreakPunctuation(QChar c) {
  static const QString breaks = QString::fromUtf8("、。，！？；：,.!?;:");
  return breaks.contains(c);
}

bool isAttachedPunctuation(QChar c) {
  return QStringLiteral(",.!?;:%)]}").contains(c);
}

bool endsSentence(const QString &word) {
  static const QString enders = QString::fromUtf8(".!?。！？…");
  return !word.isEmpty() && enders.contains(word.back());
}

// Text to put between the end of a cue and the next word.
QString separator(const QString &text, const QString &next) {
  if (text.isEmpty() || next.isEmpty())
    return {};
  if (isCjk(text.back()) || isCjk(next.front()))
    return {};
  if (isAttachedPunctuation(next.front()))
    return {};
  return QStringLiteral(" ");
}

// Hangul syllables and jamo. They are full-width, but Korean puts spaces
// between words, so isCjk() does not include them.
bool isHangul(QChar c) {
  const ushort u = c.unicode();
  return (u >= 0x1100 && u <= 0x11FF) || (u >= 0x3130 && u <= 0x318F) ||
         (u >= 0xAC00 && u <= 0xD7AF);
}

// True if one line of text fits the limits: maxLineChars and, when they are
// set, maxLineUnits and maxLineWidth.
bool lineFits(const QString &line, const CueLimits &l) {
  if (line.size() > l.maxLineChars)
    return false;
  if (l.maxLineUnits > 0 && lineUnits(line) > l.maxLineUnits)
    return false;
  return !l.textWidth || l.textWidth(line) <= l.maxLineWidth;
}

struct Split {
  int at = -1;   // The first character of line 2.
  int skip = 0;  // 1 when a space is removed at the split.
};

// Where to split text into 2 lines that both fit: the space nearest the
// middle. If no space split fits, a position between CJK characters nearest
// the middle. at == -1 when no split fits.
Split twoLineSplit(const QString &text, const CueLimits &l) {
  const int mid = text.size() / 2;
  Split best;
  for (int i = 0; i < text.size(); ++i) {
    if (text[i] != ' ')
      continue;
    if (best.at >= 0 && qAbs(i - mid) >= qAbs(best.at - 1 - mid))
      continue;
    if (lineFits(text.left(i), l) && lineFits(text.mid(i + 1), l))
      best = {i + 1, 1};
  }
  if (best.at >= 0)
    return best;
  for (int i = 1; i < text.size(); ++i) {
    if (!isCjk(text[i - 1]) && !isCjk(text[i]))
      continue;
    if (isClosingPunctuation(text[i]))
      continue; // Line 2 must not start with closing punctuation.
    if (best.at >= 0 && qAbs(i - mid) >= qAbs(best.at - mid))
      continue;
    if (lineFits(text.left(i), l) && lineFits(text.mid(i), l))
      best = {i, 0};
  }
  return best;
}

// True if text fits on 1 line, or splits into 2 lines that fit.
bool fitsTwoLines(const QString &text, const CueLimits &l) {
  return lineFits(text, l) || twoLineSplit(text, l).at >= 0;
}

QString wrapTwoLines(const QString &text, const CueLimits &l) {
  if (lineFits(text, l))
    return text;
  const Split sp = twoLineSplit(text, l);
  if (sp.at < 0)
    return text; // One long word: leave it as it is.
  return text.left(sp.at - sp.skip) + '\n' + text.mid(sp.at);
}

bool containsCjk(const QString &text) {
  for (QChar c : text)
    if (isCjk(c))
      return true;
  return false;
}

// Splits a CJK word that is longer than maxLineChars: first after each
// punctuation mark, then into pieces of maxLineChars. The time of the word is
// divided in proportion to the characters.
QList<TimedWord> splitLongCjkWords(const QList<TimedWord> &words,
                                   const CueLimits &limits) {
  static const QString breaks =
      QString::fromUtf8("、。，！？；：,.!?;:");
  QList<TimedWord> out;
  for (const TimedWord &w : words) {
    const QString text = w.text.trimmed();
    if (lineFits(text, limits) || !containsCjk(text)) {
      out.append(w);
      continue;
    }
    QStringList pieces;
    QString cur;
    for (QChar c : text) {
      cur += c;
      if (breaks.contains(c)) {
        pieces.append(cur);
        cur.clear();
      }
    }
    if (!cur.isEmpty())
      pieces.append(cur);

    const qint64 span = w.endMs - w.startMs;
    const int total = text.size();
    int before = 0;
    for (const QString &piece : std::as_const(pieces)) {
      // Parts of the piece that each fit 1 line.
      QStringList parts{QString()};
      for (QChar c : piece) {
        if (!parts.last().isEmpty() && !lineFits(parts.last() + c, limits))
          parts.append(QString());
        parts.last() += c;
      }
      for (const QString &part : std::as_const(parts)) {
        TimedWord tw;
        tw.startMs = w.startMs + span * before / total;
        before += part.size();
        tw.endMs = w.startMs + span * before / total;
        tw.text = part;
        out.append(tw);
      }
    }
  }
  return out;
}

QString joinText(const QString &a, const QString &b, bool noSpaces) {
  return a + (noSpaces ? QString() : separator(a, b)) + b;
}

bool withinSize(const QString &text, qint64 startMs, qint64 endMs,
                const CueLimits &limits) {
  return text.size() <= limits.maxChars && fitsTwoLines(text, limits) &&
         endMs - startMs <= limits.maxDurationMs;
}

} // namespace

int lineUnits(const QString &line) {
  int units = 0;
  for (QChar c : line)
    units += isCjk(c) || isHangul(c) ? 2 : 1;
  return units;
}

QList<TranscriptSegment> buildCues(const QList<TimedWord> &input,
                                   const CueLimits &limits) {
  const QList<TimedWord> words = splitLongCjkWords(input, limits);
  QList<TranscriptSegment> cues;
  TranscriptSegment cur;
  bool open = false;

  auto close = [&] {
    if (!open)
      return;
    cues.append(cur);
    cur = TranscriptSegment();
    open = false;
  };

  for (const TimedWord &w : words) {
    const QString text = w.text.trimmed();
    if (text.isEmpty())
      continue;

    if (open) {
      const QString joined = joinText(cur.text, text, limits.noSpaces);
      const bool pause = w.startMs - cur.endMs >= limits.maxGapMs;
      if (pause || !withinSize(joined, cur.startMs, w.endMs, limits))
        close();
      else {
        cur.text = joined;
        cur.endMs = w.endMs;
      }
    }

    if (!open) {
      cur.startMs = w.startMs;
      cur.endMs = w.endMs;
      cur.text = text;
      open = true;
    }

    if (endsSentence(text))
      close();
  }
  close();

  // Join a cue that is too short to read with the next cue, if it fits.
  for (int i = 0; i + 1 < cues.size();) {
    TranscriptSegment &c = cues[i];
    const TranscriptSegment &next = cues[i + 1];
    const QString joined = joinText(c.text, next.text, limits.noSpaces);
    if (c.endMs - c.startMs < limits.minDurationMs &&
        withinSize(joined, c.startMs, next.endMs, limits)) {
      c.text = joined;
      c.endMs = next.endMs;
      cues.removeAt(i + 1);
    } else {
      ++i;
    }
  }

  for (int i = 0; i < cues.size(); ++i) {
    cues[i].index = i + 1;
    cues[i].text = wrapTwoLines(cues[i].text, limits);
  }
  return cues;
}

namespace {

// One unit that a split cannot cut: a word between spaces, or 1 CJK
// character.
struct Unit {
  QString text;
  bool spaceBefore = false;
};

QList<Unit> units(const QString &text) {
  QList<Unit> out;
  bool space = false;
  for (QChar c : text) {
    if (c.isSpace()) {
      space = true;
      continue;
    }
    const bool cjk = isCjk(c);
    // Closing punctuation stays with the unit before it, so that no line
    // and no piece starts with it.
    if (!out.isEmpty() && !space && isClosingPunctuation(c)) {
      out.last().text += c;
      continue;
    }
    const bool newUnit = out.isEmpty() || space || cjk ||
                         isCjk(out.last().text.back());
    if (newUnit)
      out.append({QString(c), space && !out.isEmpty()});
    else
      out.last().text += c;
    space = false;
  }
  return out;
}

// Joins the lines of a cue into 1 line: with a space, but not between CJK
// characters.
QString unwrap(const QString &text) {
  const QStringList lines = text.split('\n', Qt::SkipEmptyParts);
  QString out;
  for (const QString &raw : lines) {
    const QString line = raw.trimmed();
    if (line.isEmpty())
      continue;
    if (!out.isEmpty() && !isCjk(out.back()) && !isCjk(line.front()))
      out += ' ';
    out += line;
  }
  return out;
}

QString joinUnits(const QList<Unit> &us, int from, int to) {
  QString out;
  for (int i = from; i < to; ++i)
    out += (i > from && us[i].spaceBefore ? " " : "") + us[i].text;
  return out;
}

double measure(const QString &text, const CueLimits &l) {
  return l.textWidth ? l.textWidth(text) : text.size();
}

// Pieces of units that each fit 2 lines and are not wider than softMax. A
// piece ends after a punctuation mark when one is in its second half. A unit
// that does not fit alone (a very long word) becomes a piece of its own.
QStringList makePieces(const QList<Unit> &us, const CueLimits &l,
                       double softMax) {
  QStringList out;
  int from = 0;
  while (from < us.size()) {
    int to = from + 1;
    while (to < us.size()) {
      const QString next = joinUnits(us, from, to + 1);
      if (!fitsTwoLines(next, l) || measure(next, l) > softMax)
        break;
      ++to;
    }
    if (to < us.size()) {
      const int half = from + (to - from) / 2;
      for (int j = to - 1; j >= half && j > from; --j) {
        if (isBreakPunctuation(us[j].text.back())) {
          to = j + 1;
          break;
        }
      }
    }
    out.append(joinUnits(us, from, to));
    from = to;
  }
  return out;
}

int visibleChars(const QString &text) {
  int n = 0;
  for (QChar c : text)
    n += c.isSpace() ? 0 : 1;
  return n;
}

} // namespace

QList<TranscriptSegment> fitCues(const QList<TranscriptSegment> &input,
                                 const CueLimits &limits) {
  QList<TranscriptSegment> out;
  for (const TranscriptSegment &seg : input) {
    const QString text = unwrap(seg.text);
    if (text.isEmpty())
      continue;
    if (fitsTwoLines(text, limits)) {
      TranscriptSegment c = seg;
      c.text = wrapTwoLines(text, limits);
      out.append(c);
      continue;
    }
    // First find the smallest number of pieces, then make pieces of about
    // the same width, so that no piece is very short.
    const QList<Unit> us = units(text);
    QStringList pieces = makePieces(us, limits, 1e18);
    if (pieces.size() > 1) {
      const double soft = measure(text, limits) / pieces.size() * 1.15;
      const QStringList even = makePieces(us, limits, soft);
      if (even.size() <= pieces.size())
        pieces = even;
    }
    const qint64 span = seg.endMs - seg.startMs;
    const int total = qMax(1, visibleChars(text));
    int before = 0;
    for (const QString &piece : std::as_const(pieces)) {
      TranscriptSegment c;
      c.startMs = seg.startMs + span * before / total;
      before += visibleChars(piece);
      c.endMs = seg.startMs + span * before / total;
      c.text = wrapTwoLines(piece, limits);
      out.append(c);
    }
  }
  for (int i = 0; i < out.size(); ++i)
    out[i].index = i + 1;
  return out;
}
