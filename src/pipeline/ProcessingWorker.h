#pragma once
#include "../core/CueBuilder.h"
#include "Job.h"
#include <QObject>
#include <QRunnable>
#include <atomic>
#include <memory>


class ProcessingWorker : public QObject, public QRunnable {
  Q_OBJECT
public:
  // cancelFlag is shared with BatchProcessor, which sets it to cancel the
  // job. A null flag means that the job cannot be cancelled from outside.
  explicit ProcessingWorker(
      const Job &job,
      std::shared_ptr<std::atomic<bool>> cancelFlag = nullptr,
      QObject *parent = nullptr);
  void run() override;

signals:
  void progress(int jobId, int percent, const QString &stage);
  void finished(int jobId, const QString &outputPath);
  // The job goes on, but the user must know this (for example: some parts
  // of the audio repeated a token). Comes before finished().
  void warning(int jobId, const QString &message);
  void failed(int jobId, const QString &error);

private:
  // The steps of run(), in sequence.
  // An empty string if the translation settings can be used, else the
  // problem. It asks the translation server, so it runs before the
  // transcription.
  QString translationSettingsProblem() const;
  CueLimits cueLimitsForJob() const;
  // Emits failed() itself on a failure.
  bool extractAudio(const QString &tempWav);
  bool transcribe(const QString &wavPath, const CueLimits &cueLimits,
                  QList<TranscriptSegment> &segments, QString &warning,
                  QString &error);
  // Returns an empty string, or the translation error.
  QString translate(QList<TranscriptSegment> &segments);
  bool writeSrt(const QList<TranscriptSegment> &segments);
  // Returns an empty string, or the problem with the embed.
  QString embed();

  bool translates() const;
  bool translatesWith(TranslationMethod method) const;

  bool cancelled() const { return m_cancel->load(); }

  Job m_job;
  std::shared_ptr<std::atomic<bool>> m_cancel;
};
