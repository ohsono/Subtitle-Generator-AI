#pragma once
#include "JobQueue.h"
#include <QAtomicInt>
#include <QHash>
#include <QObject>
#include <QThreadPool>
#include <atomic>
#include <memory>


class BatchProcessor : public QObject {
  Q_OBJECT
public:
  explicit BatchProcessor(JobQueue *queue, QObject *parent = nullptr);
  ~BatchProcessor();

  void start(int parallelCount = 1);
  // Starts no new job. The jobs that run now continue to the end.
  void pause();
  void resume();
  // Stops the jobs that run now and removes the jobs that have not started.
  void cancel();
  // Stops one job, or removes it from the queue if it has not started.
  void cancelJob(int jobId);
  void setParallelCount(int count);

  bool isRunning() const;
  bool isPaused() const;
  int activeJobCount() const;

signals:
  void jobStarted(int jobId, const QString &filePath);
  void jobProgress(int jobId, int percent, const QString &stage);
  void jobFinished(int jobId, const QString &outputPath);
  // A job that goes on or finishes, with a message for the user.
  void jobWarning(int jobId, const QString &message);
  void jobFailed(int jobId, const QString &error);
  // The user stopped the job, or removed it before it started.
  void jobCancelled(int jobId);
  void pausedChanged(bool paused);
  void allJobsCompleted();
  void processingCancelled();

private slots:
  void dispatchNext();

private:
  void setPaused(bool paused);
  // Removes the stop flag of a job that ended. Returns true if it was set.
  bool takeCancelFlag(int jobId);

  JobQueue *m_queue;
  QThreadPool m_pool;
  QAtomicInt m_activeCount;
  bool m_running = false;
  int m_parallelCount = 1;
  // One stop flag for each job that runs now. Only the UI thread uses this
  // map. Each worker keeps its own copy of the pointer to its flag.
  QHash<int, std::shared_ptr<std::atomic<bool>>> m_cancelFlags;
};
