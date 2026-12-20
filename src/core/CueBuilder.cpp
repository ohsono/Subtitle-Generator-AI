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

// The position at which to split text into 2 lines of maxLineChars or less:
// the space nearest the middle among the splits that fit. Text without spaces
// (CJK) splits at the middle. Returns -1 when no split fits.
int twoLineSplit(const QString &text, int maxLineChars) {
  const int mid = text.size() / 2;
  int best = -1;
  for (int i = 0; i < text.size(); ++i) {
    if (text[i] != ' ' || i > maxLineChars || text.size() - i - 1 > maxLineChars)
      continue;
    if (best < 0 || qAbs(i - mid) < qAbs(best - mid))
      best = i;
  }
  return best;
}

bool cjkAtMiddle(const QString &text) {
  const int mid = text.size() / 2;
  return mid > 0 && (isCjk(text[mid - 1]) || isCjk(text[mid]));
}

// True if text fits on 1 line, or splits into 2 lines that fit.
bool fitsTwoLines(const QString &text, int maxLineChars) {
  if (text.size() <= maxLineChars)
    return true;
  if (twoLineSplit(text, maxLineChars) >= 0)
    return true;
  return !text.contains(' ') && cjkAtMiddle(text) &&
         text.size() <= 2 * maxLineChars;
}

QString wrapTwoLines(const QString &text, int maxLineChars) {
  if (text.size() <= maxLineChars)
    return text;
  const int at = twoLineSplit(text, maxLineChars);
  if (at >= 0)
    return text.left(at) + '\n' + text.mid(at + 1);
  if (!text.contains(' ') && cjkAtMiddle(text)) {
    const int mid = text.size() / 2;
    return text.left(mid) + '\n' + text.mid(mid);
  }
  return text; // One long word: leave it as it is.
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
                                   int maxLineChars) {
  static const QString breaks =
      QString::fromUtf8("、。，！？；：,.!?;:");
  QList<TimedWord> out;
  for (const TimedWord &w : words) {
    const QString text = w.text.trimmed();
    if (text.size() <= maxLineChars || !containsCjk(text)) {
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
      for (int i = 0; i < piece.size(); i += maxLineChars) {
        const QString part = piece.mid(i, maxLineChars);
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
  return text.size() <= limits.maxChars &&
         fitsTwoLines(text, limits.maxLineChars) &&
         endMs - startMs <= limits.maxDurationMs;
}

} // namespace

QList<TranscriptSegment> buildCues(const QList<TimedWord> &input,
                                   const CueLimits &limits) {
  const QList<TimedWord> words = splitLongCjkWords(input, limits.maxLineChars);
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
    cues[i].text = wrapTwoLines(cues[i].text, limits.maxLineChars);
  }
  return cues;
}
