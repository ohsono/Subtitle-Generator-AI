#pragma once
#include <QSize>
#include <QString>

namespace MediaProbe {

// The display size of the first video stream of a file, read with ffprobe.
// A rotation of 90 or 270 degrees (phone videos) swaps width and height.
// Returns an invalid QSize when the file has no video stream, or only cover
// art, or when ffprobe is missing or fails.
QSize videoSize(const QString &path);

} // namespace MediaProbe
