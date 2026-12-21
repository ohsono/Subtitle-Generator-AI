#pragma once
#include "CueBuilder.h"
#include <QSize>
#include <QString>

namespace SubtitleLayout {

// The size to use when the input has no video stream.
inline QSize fallbackVideoSize() { return {1920, 1080}; }

// Line limits so that each line of a subtitle stays inside the video when
// ffmpeg burns it in. The model is that of libass for an SRT file in the
// ffmpeg 'subtitles' filter: a script of 384 x 288 units, left and right
// margins of 10 units, glyphs scaled by height / 288, and a font size that
// is the height of a line (ascent + descent). The width of the text comes
// from Qt font metrics of fontName (Qt uses a near font when it is missing).
// An invalid videoSize uses fallbackVideoSize(). The 42-character limit of
// CueLimits also stays.
CueLimits limitsForVideo(QSize videoSize, const QString &fontName,
                         int fontSize, int outline);

// The maximum width of a line when "Wrap text to fit the frame" is on, in
// lineUnits(): 42 Latin characters or 21 CJK characters.
inline int frameLineUnits() { return 42; }

} // namespace SubtitleLayout
