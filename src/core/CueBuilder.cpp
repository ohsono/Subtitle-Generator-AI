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

} // namespace

QList<TranscriptSegment> buildCues(const QList<TimedWord> &words,
                                   const CueLimits &limits) {
  QList<TranscriptSegment> cues;
  TranscriptSegment cur;
  bool open = false;

  auto close = [&] {
    if (!open)
      return;
    cur.index = cues.size() + 1;
    cur.text = wrapTwoLines(cur.text, limits.maxLineChars);
    cues.append(cur);
    cur = TranscriptSegment();
    open = false;
  };

  for (const TimedWord &w : words) {
    const QString text = w.text.trimmed();
    if (text.isEmpty())
      continue;

    if (open) {
      const QString sep = limits.noSpaces ? QString() : separator(cur.text, text);
      const QString joined = cur.text + sep + text;
      const bool pause = w.startMs - cur.endMs >= limits.maxGapMs;
      const bool tooLong = joined.size() > limits.maxChars ||
                           !fitsTwoLines(joined, limits.maxLineChars);
      const bool tooSlow = w.endMs - cur.startMs > limits.maxDurationMs;
      if (pause || tooLong || tooSlow)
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
  return cues;
}
