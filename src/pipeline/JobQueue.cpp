#include "JobQueue.h"
#include <QMutexLocker>

JobQueue::JobQueue(QObject *parent) : QObject(parent) {}

void JobQueue::enqueue(const Job &job) {
  QMutexLocker lock(&m_mutex);
  m_queue.push_back(job);
  m_allJobs.append(job);
  emit jobEnqueued(job.id);
  emit sizeChanged(static_cast<int>(m_queue.size()));
}

bool JobQueue::dequeue(Job &job) {
  // BatchProcessor calls this on the UI thread, so it must not wait. A wait
  // here froze the app, because resume() also needs the UI thread.
  QMutexLocker lock(&m_mutex);
  if (m_paused || m_queue.empty())
    return false;

  job = m_queue.front();
  m_queue.pop_front();
  emit sizeChanged(static_cast<int>(m_queue.size()));
  return true;
}

void JobQueue::pause() {
  QMutexLocker lock(&m_mutex);
  m_paused = true;
}

void JobQueue::resume() {
  QMutexLocker lock(&m_mutex);
  m_paused = false;
}

bool JobQueue::removeQueued(int jobId) {
  QMutexLocker lock(&m_mutex);
  for (auto it = m_queue.begin(); it != m_queue.end(); ++it) {
    if (it->id == jobId) {
      m_queue.erase(it);
      emit sizeChanged(static_cast<int>(m_queue.size()));
      return true;
    }
  }
  return false;
}

QList<int> JobQueue::takeAllQueued() {
  QMutexLocker lock(&m_mutex);
  QList<int> ids;
  for (const Job &j : m_queue)
    ids.append(j.id);
  m_queue.clear();
  emit sizeChanged(0);
  return ids;
}

int JobQueue::size() const {
  QMutexLocker lock(&m_mutex);
  return static_cast<int>(m_queue.size());
}

bool JobQueue::isEmpty() const {
  QMutexLocker lock(&m_mutex);
  return m_queue.empty();
}

bool JobQueue::isPaused() const {
  QMutexLocker lock(&m_mutex);
  return m_paused;
}

QList<Job> JobQueue::allJobs() const {
  QMutexLocker lock(&m_mutex);
  return m_allJobs;
}

Job JobQueue::jobById(int id) const {
  QMutexLocker lock(&m_mutex);
  for (const Job &j : m_allJobs)
    if (j.id == id)
      return j;
  return Job();
}

void JobQueue::updateJob(const Job &job) {
  QMutexLocker lock(&m_mutex);
  for (Job &j : m_allJobs) {
    if (j.id == job.id) {
      j = job;
      return;
    }
  }
}
