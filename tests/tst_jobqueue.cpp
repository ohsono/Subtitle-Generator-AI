// Unit tests for JobQueue. No model and no ffmpeg are necessary.
#include "pipeline/JobQueue.h"
#include <QtTest>

// Job.h declares the counter. The app defines it in ProcessingWorker.cpp,
// which this test does not link.
QAtomicInt Job::s_idCounter(1);

class TstJobQueue : public QObject {
  Q_OBJECT
private slots:
  void dequeueGivesJobsInOrder();
  void dequeueOnEmptyReturnsFalse();
  void dequeueWhenPausedReturnsFalseAtOnce();
  void resumeAllowsDequeueAgain();
  void removeQueuedRemovesOnlyThatJob();
  void removeQueuedUnknownIdReturnsFalse();
  void takeAllQueuedReturnsIdsAndEmptiesQueue();
  void queueWorksAfterTakeAll();
  void outputPathHasNoDoubleSlash();
};

static Job makeJob(const QString &path) {
  Job j;
  j.inputPath = path;
  return j;
}

void TstJobQueue::dequeueGivesJobsInOrder() {
  JobQueue q;
  const Job a = makeJob("a"), b = makeJob("b");
  q.enqueue(a);
  q.enqueue(b);
  Job out;
  QVERIFY(q.dequeue(out));
  QCOMPARE(out.id, a.id);
  QVERIFY(q.dequeue(out));
  QCOMPARE(out.id, b.id);
  QVERIFY(q.isEmpty());
}

void TstJobQueue::dequeueOnEmptyReturnsFalse() {
  JobQueue q;
  Job out;
  QVERIFY(!q.dequeue(out));
}

void TstJobQueue::dequeueWhenPausedReturnsFalseAtOnce() {
  // The old dequeue waited while paused, and froze the UI thread.
  JobQueue q;
  q.enqueue(makeJob("a"));
  q.pause();
  QVERIFY(q.isPaused());
  QElapsedTimer t;
  t.start();
  Job out;
  QVERIFY(!q.dequeue(out));
  QVERIFY(t.elapsed() < 100);
  QCOMPARE(q.size(), 1);
}

void TstJobQueue::resumeAllowsDequeueAgain() {
  JobQueue q;
  const Job a = makeJob("a");
  q.enqueue(a);
  q.pause();
  q.resume();
  QVERIFY(!q.isPaused());
  Job out;
  QVERIFY(q.dequeue(out));
  QCOMPARE(out.id, a.id);
}

void TstJobQueue::removeQueuedRemovesOnlyThatJob() {
  JobQueue q;
  const Job a = makeJob("a"), b = makeJob("b"), c = makeJob("c");
  q.enqueue(a);
  q.enqueue(b);
  q.enqueue(c);
  QSignalSpy sizeSpy(&q, &JobQueue::sizeChanged);
  QVERIFY(q.removeQueued(b.id));
  QCOMPARE(q.size(), 2);
  QCOMPARE(sizeSpy.count(), 1);
  QCOMPARE(sizeSpy.at(0).at(0).toInt(), 2);
  Job out;
  QVERIFY(q.dequeue(out));
  QCOMPARE(out.id, a.id);
  QVERIFY(q.dequeue(out));
  QCOMPARE(out.id, c.id);
}

void TstJobQueue::removeQueuedUnknownIdReturnsFalse() {
  JobQueue q;
  const Job a = makeJob("a");
  q.enqueue(a);
  QVERIFY(!q.removeQueued(a.id + 1000));
  QCOMPARE(q.size(), 1);
}

void TstJobQueue::takeAllQueuedReturnsIdsAndEmptiesQueue() {
  JobQueue q;
  const Job a = makeJob("a"), b = makeJob("b");
  q.enqueue(a);
  q.enqueue(b);
  const QList<int> ids = q.takeAllQueued();
  QCOMPARE(ids, (QList<int>{a.id, b.id}));
  QVERIFY(q.isEmpty());
}

void TstJobQueue::queueWorksAfterTakeAll() {
  // The old cancelAll() set a flag that never reset, so a new batch never ran.
  JobQueue q;
  q.enqueue(makeJob("a"));
  q.takeAllQueued();
  const Job b = makeJob("b");
  q.enqueue(b);
  Job out;
  QVERIFY(q.dequeue(out));
  QCOMPARE(out.id, b.id);
}

void TstJobQueue::outputPathHasNoDoubleSlash() {
  QCOMPARE(outputBasePath("/out/sub", "/in/a.b.mp4"), QString("/out/sub/a.b"));
  // A folder that ends in a slash gave "/out/sub//a.b".
  QCOMPARE(outputBasePath("/out/sub/", "/in/a.b.mp4"), QString("/out/sub/a.b"));
  QCOMPARE(outputBasePath("/", "/in/a.mp4"), QString("/a"));
  QCOMPARE(outputBasePath("C:/", "/in/a.mp4"), QString("C:/a"));
  QCOMPARE(outputBasePath("C:\\out\\", "/in/a.mp4"), QString("C:\\out/a"));
}

QTEST_GUILESS_MAIN(TstJobQueue)
#include "tst_jobqueue.moc"
