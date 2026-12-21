#include "AudioPieces.h"
#include <QRegularExpression>
#include <cmath>
#include <limits>

namespace AudioPieces {

namespace {

// The start of the window with the lowest RMS energy in [from, to). The
// first window wins when two are equal.
qint64 quietestPoint(const float *pcm, qint64 from, qint64 to, qint64 window) {
  if (to - from <= window)
    return (from + to) / 2;
  double lowest = std::numeric_limits<double>::infinity();
  qint64 best = from;
  for (qint64 i = from; i + window <= to; i += window) {
    double sum = 0.0;
    for (qint64 j = i; j < i + window; ++j)
      sum += double(pcm[j]) * double(pcm[j]);
    const double energy = std::sqrt(sum / double(window));
    if (energy < lowest) {
      lowest = energy;
      best = i;
    }
  }
  return best;
}

} // namespace

QList<AudioSpan> split(const float *pcm, qint64 nSamples, int sampleRate,
                       double maxSeconds, double searchSeconds,
                       int windowSamples) {
  QList<AudioSpan> spans;
  if (nSamples <= 0)
    return spans;
  const qint64 maxLen = qMax<qint64>(1, qRound64(maxSeconds * sampleRate));
  const qint64 search =
      qBound<qint64>(1, qRound64(searchSeconds * sampleRate), maxLen);
  const qint64 window = qMax(1, windowSamples);

  qint64 start = 0;
  while (nSamples - start > maxLen) {
    const qint64 to = start + maxLen;
    qint64 cut = quietestPoint(pcm, to - search, to, window);
    cut = qBound(start + 1, cut, nSamples);
    spans.append({start, cut});
    start = cut;
  }
  spans.append({start, nSamples});
  return spans;
}

int repeatedLength(const QString &text) {
  static const QRegularExpression space(QStringLiteral("\\s+"));
  static const QRegularExpression loop(
      QStringLiteral("(.{1,8}?)\\1{7,}"),
      QRegularExpression::DotMatchesEverythingOption);
  QString compact = text;
  compact.remove(space);
  int total = 0;
  auto it = loop.globalMatch(compact);
  while (it.hasNext())
    total += it.next().capturedLength(0);
  return total;
}

bool isLoop(const QString &text) { return repeatedLength(text) >= 40; }

} // namespace AudioPieces
