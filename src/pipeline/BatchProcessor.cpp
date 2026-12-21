#include "BatchProcessor.h"
#include "ProcessingWorker.h"
#include <QMetaObject>

BatchProcessor::BatchProcessor(JobQueue *queue, QObject *parent)
    : QObject(parent), m_queue(queue) {
  m_pool.setMaxThreadCount(1);
}

BatchProcessor::~BatchProcessor() { m_pool.waitForDone(5000); }

void BatchProcessor::start(int parallelCount) {
  m_parallelCount = parallelCount;
  m_pool.setMaxThreadCount(parallelCount);
  m_running = true;
  setPaused(false); // A new batch does not start as paused.
  dispatchNext();
}

void BatchProcessor::setPaused(bool paused) {
  if (m_queue->isPaused() == paused)
    return;
  if (paused)
    m_queue->pause();
  else
    m_queue->resume();
  emit pausedChanged(paused);
}

void BatchProcessor::pause() {
  if (m_running)
    setPaused(true);
}

void BatchProcessor::resume() {
  setPaused(false);
  if (m_running)
    dispatchNext();
}

void BatchProcessor::cancel() {
  for (int id : m_queue->takeAllQueued())
    emit jobCancelled(id);
  for (const auto &flag : std::as_const(m_cancelFlags))
    flag->store(true); // The workers stop at their next check.
  setPaused(false);
  emit processingCancelled();
  // When no job runs, this ends the batch now. Otherwise the last worker
  // that stops ends it.
  QMetaObject::invokeMethod(this, "dispatchNext", Qt::QueuedConnection);
}

void BatchProcessor::cancelJob(int jobId) {
  if (m_queue->removeQueued(jobId)) {
    emit jobCancelled(jobId);
    QMetaObject::invokeMethod(this, "dispatchNext", Qt::QueuedConnection);
    return;
  }
  if (auto flag = m_cancelFlags.value(jobId))
    flag->store(true);
}

bool BatchProcessor::takeCancelFlag(int jobId) {
  const auto flag = m_cancelFlags.take(jobId);
  return flag && flag->load();
}

void BatchProcessor::setParallelCount(int count) {
  m_parallelCount = count;
  m_pool.setMaxThreadCount(count);
}

bool BatchProcessor::isRunning() const { return m_running; }
bool BatchProcessor::isPaused() const { return m_queue->isPaused(); }
int BatchProcessor::activeJobCount() const {
  return m_activeCount.loadAcquire();
}

void BatchProcessor::dispatchNext() {
  while (m_running && m_activeCount.loadAcquire() < m_parallelCount) {
    Job job;
    if (!m_queue->dequeue(job)) {
      if (m_activeCount.loadAcquire() == 0 && m_queue->isEmpty()) {
        m_running = false;
        emit allJobsCompleted();
      }
      return;
    }

    m_activeCount.fetchAndAddOrdered(1);
    auto flag = std::make_shared<std::atomic<bool>>(false);
    m_cancelFlags.insert(job.id, flag);
    ProcessingWorker *worker = new ProcessingWorker(job, flag);
    worker->setAutoDelete(true);

    connect(worker, &ProcessingWorker::progress, this,
            &BatchProcessor::jobProgress, Qt::QueuedConnection);
    connect(worker, &ProcessingWorker::warning, this,
            &BatchProcessor::jobWarning, Qt::QueuedConnection);
    connect(
        worker, &ProcessingWorker::finished, this,
        [this](int id, const QString &out) {
          m_cancelFlags.remove(id);
          m_activeCount.fetchAndSubOrdered(1);
          emit jobFinished(id, out);
          QMetaObject::invokeMethod(this, "dispatchNext", Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
    connect(
        worker, &ProcessingWorker::failed, this,
        [this](int id, const QString &err) {
          const bool stopped = takeCancelFlag(id);
          m_activeCount.fetchAndSubOrdered(1);
          if (stopped)
            emit jobCancelled(id);
          else
            emit jobFailed(id, err);
          QMetaObject::invokeMethod(this, "dispatchNext", Qt::QueuedConnection);
        },
        Qt::QueuedConnection);

    emit jobStarted(job.id, job.inputPath);
    m_pool.start(worker);
  }
}
