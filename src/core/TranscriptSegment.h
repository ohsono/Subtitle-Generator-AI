#pragma once
#include <QString>
#include <QtGlobal>

// One subtitle cue. Times are in milliseconds from the start of the audio.
struct TranscriptSegment {
  int index = 0;
  qint64 startMs = 0;
  qint64 endMs = 0;
  QString text;
};
