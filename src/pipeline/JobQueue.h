#pragma once
#include "Job.h"
#include <QList>
#include <QMutex>
#include <QObject>
#include <deque>
#include <memory>


class JobQueue : public QObject {
  Q_OBJECT
public:
  explicit JobQueue(QObject *parent = nullptr);

  void enqueue(const Job &job);
  // Does not wait. Returns false when the queue is paused or empty.
  bool dequeue(Job &job);
  void pause();
  void resume();
  // Removes one job that has not started. Returns false if it is not queued.
  bool removeQueued(int jobId);
  // Removes all jobs that have not started and returns their ids.
  QList<int> takeAllQueued();

  int size() const;
  bool isEmpty() const;
  bool isPaused() const;
  QList<Job> allJobs() const;
  Job jobById(int id) const;
  void updateJob(const Job &job);

signals:
  void jobEnqueued(int jobId);
  void sizeChanged(int size);

private:
  mutable QMutex m_mutex;
  std::deque<Job> m_queue;
  QList<Job> m_allJobs;
  bool m_paused = false;
};
