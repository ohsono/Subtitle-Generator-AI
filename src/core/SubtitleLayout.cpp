#include "SubtitleLayout.h"
#include <QFont>
#include <QFontMetricsF>
#include <memory>

namespace SubtitleLayout {

CueLimits limitsForVideo(QSize videoSize, const QString &fontName,
                         int fontSize, int outline) {
  if (!videoSize.isValid() || videoSize.isEmpty())
    videoSize = fallbackVideoSize();

  // libass positions in x scale by width / 384, but glyphs scale by
  // height / 288. So the usable width, in script units of glyph size, is:
  const double marginsPx = videoSize.width() * 20.0 / 384.0;
  const double scale = videoSize.height() / 288.0;
  CueLimits limits;
  // 3% of the width stays free, because the font of libass can differ a
  // little from the font that Qt measures.
  limits.maxLineWidth = (videoSize.width() - marginsPx) / scale * 0.97;

  // Measure at a large pixel size for precision, then scale to fontSize.
  QFont font(fontName.isEmpty() ? QStringLiteral("Arial") : fontName);
  font.setPixelSize(100);
  auto metrics = std::make_shared<QFontMetricsF>(font);
  const double lineHeight = metrics->ascent() + metrics->descent();
  const double k = lineHeight > 0 ? fontSize / lineHeight : fontSize / 100.0;
  const double border = 2.0 * qMax(0, outline);
  limits.textWidth = [metrics, k, border](const QString &line) {
    return metrics->horizontalAdvance(line) * k + border;
  };
  return limits;
}

} // namespace SubtitleLayout
