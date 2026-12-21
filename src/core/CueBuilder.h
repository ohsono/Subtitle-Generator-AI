#pragma once
#include "TranscriptSegment.h"
#include <QList>
#include <QString>
#include <functional>

// One word with its time, as a model with word timestamps (for example
// Cohere Transcribe 2) gives it. Times are in milliseconds.
struct TimedWord {
  qint64 startMs = 0;
  qint64 endMs = 0;
  QString text;
};

// The limits for one subtitle cue.
struct CueLimits {
  qint64 maxGapMs = 600;       // A pause of this length or more starts a new cue.
  int maxChars = 84;           // 2 lines of maxLineChars.
  int maxLineChars = 42;       // A longer cue is split into 2 lines.
  qint64 maxDurationMs = 6000; // The longest time that one cue stays on screen.
  // A shorter cue joins the next cue if the result stays in the size limits
  // (2 lines of maxLineChars, maxChars and maxDurationMs). 0 turns it off.
  qint64 minDurationMs = 1000;
  // Join all words without spaces. Set it for zh and ja: Cohere then gives
  // one token per word, digits included.
  bool noSpaces = false;
  // The width of one line of text, in the unit of maxLineWidth. When it is
  // set, a line must also fit maxLineWidth. When it is empty, only
  // maxLineChars limits a line. SubtitleLayout makes it from the video size
  // and the font.
  std::function<double(const QString &)> textWidth;
  double maxLineWidth = 0;
  // The maximum of lineUnits() for one line. It does not depend on a font,
  // so the line also fits in a video player that uses a large font. 0 turns
  // it off. The setting "Wrap text to fit the frame" sets it.
  int maxLineUnits = 0;
};

// The width of a line in units: 2 for a CJK or Hangul character (a
// full-width character), and 1 for other characters.
int lineUnits(const QString &line);

// Groups words into subtitle cues. A cue also ends after a word that ends a
// sentence. Han, Hiragana and Katakana text is joined without spaces. A CJK
// word longer than maxLineChars (Cohere in auto mode can return a full
// sentence as 1 word) is first split after its punctuation, then at
// maxLineChars, with times in proportion to the characters.
QList<TranscriptSegment> buildCues(const QList<TimedWord> &words,
                                   const CueLimits &limits = CueLimits());

// Makes each cue fit 2 lines: it wraps a cue that fits, and splits a cue
// that does not fit into 2 or more cues. The time of a split cue is divided
// in proportion to the characters. Use it for cues without word times
// (Whisper) and for translated text. A line break in the input is ignored.
QList<TranscriptSegment> fitCues(const QList<TranscriptSegment> &cues,
                                 const CueLimits &limits = CueLimits());
