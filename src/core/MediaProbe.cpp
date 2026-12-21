#include "MediaProbe.h"
#include "FfmpegLocator.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <cmath>

namespace MediaProbe {

QSize videoSize(const QString &path) {
  const QString ffprobe = FfmpegLocator::ffprobePath();
  if (ffprobe.isEmpty())
    return {};
  QProcess proc;
  // All ffprobe versions know -show_streams. A section name in
  // -show_entries can differ: ffprobe 4.4 stops on "stream_side_data".
  // Old versions give the rotation in tags.rotate, new versions in
  // side_data_list. The loop below reads both.
  proc.start(ffprobe, {"-v", "error", "-select_streams", "v", "-show_streams",
                       "-of", "json", path});
  if (!proc.waitForFinished(15000)) {
    proc.kill();
    return {};
  }
  const QJsonArray streams =
      QJsonDocument::fromJson(proc.readAllStandardOutput())
          .object()
          .value("streams")
          .toArray();
  for (const QJsonValue &v : streams) {
    const QJsonObject s = v.toObject();
    // An MP3 or M4A file can hold its cover art as a video stream.
    if (s.value("disposition").toObject().value("attached_pic").toInt() == 1)
      continue;
    const int w = s.value("width").toInt();
    const int h = s.value("height").toInt();
    if (w <= 0 || h <= 0)
      continue;
    int rotation = s.value("tags").toObject().value("rotate").toString().toInt();
    for (const QJsonValue &sd : s.value("side_data_list").toArray())
      if (sd.toObject().contains("rotation"))
        rotation = sd.toObject().value("rotation").toInt();
    const bool sideways = std::abs(rotation) % 180 == 90;
    return sideways ? QSize(h, w) : QSize(w, h);
  }
  return {};
}

} // namespace MediaProbe
