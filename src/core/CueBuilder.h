#pragma once
#include "TranscriptSegment.h"
#include <QList>
#include <QString>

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
  // Join all words without spaces. Set it for zh and ja: Cohere then gives
  // one token per word, digits included.
  bool noSpaces = false;
};

// Groups words into subtitle cues. A cue also ends after a word that ends a
// sentence. Han, Hiragana and Katakana text is joined without spaces.
QList<TranscriptSegment> buildCues(const QList<TimedWord> &words,
                                   const CueLimits &limits = CueLimits());
