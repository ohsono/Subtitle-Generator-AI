// Unit tests for the Job Queue buttons on the Processing panel. They run with
// QT_QPA_PLATFORM=offscreen, so no screen is necessary.
#include "ui/panels/ProgressPanel.h"
#include <QLabel>
#include <QPushButton>
#include <QtTest>

QAtomicInt Job::s_idCounter(1);

class TstProgressPanel : public QObject {
  Q_OBJECT
private slots:
  void buttonsAreOffWithoutBatch();
  void pauseButtonTogglesToResume();
  void stopAllSendsRequest();
  void rowStopButtonSendsJobId();
  void rowStopButtonHidesWhenJobEnds();
  void allCompleteTurnsButtonsOff();
  void warningStaysOnFinishedRow();
};

static QPushButton *button(ProgressPanel &p, const QString &text) {
  for (QPushButton *b : p.findChildren<QPushButton *>())
    if (b->text() == text)
      return b;
  return nullptr;
}

static QPushButton *rowStopButton(ProgressPanel &p, int index) {
  QList<QPushButton *> found;
  for (QPushButton *b : p.findChildren<QPushButton *>())
    if (b->toolTip() == "Stop this job")
      found.append(b);
  return index < found.size() ? found.at(index) : nullptr;
}

static Job makeJob(const QString &path) {
  Job j;
  j.inputPath = path;
  return j;
}

void TstProgressPanel::buttonsAreOffWithoutBatch() {
  ProgressPanel p;
  QVERIFY(button(p, "Pause"));
  QVERIFY(button(p, "Stop All"));
  QVERIFY(!button(p, "Pause")->isEnabled());
  QVERIFY(!button(p, "Stop All")->isEnabled());
  p.setBatchActive(true);
  QVERIFY(button(p, "Pause")->isEnabled());
  QVERIFY(button(p, "Stop All")->isEnabled());
}

void TstProgressPanel::pauseButtonTogglesToResume() {
  ProgressPanel p;
  p.setTotalJobs(2);
  p.setBatchActive(true);
  QSignalSpy pauseSpy(&p, &ProgressPanel::pauseRequested);
  QSignalSpy resumeSpy(&p, &ProgressPanel::resumeRequested);

  QTest::mouseClick(button(p, "Pause"), Qt::LeftButton);
  QCOMPARE(pauseSpy.count(), 1);
  // The text changes only when the processor reports the new state.
  p.onPausedChanged(true);
  QVERIFY(button(p, "Resume"));
  QVERIFY(!button(p, "Pause"));

  QTest::mouseClick(button(p, "Resume"), Qt::LeftButton);
  QCOMPARE(resumeSpy.count(), 1);
  p.onPausedChanged(false);
  QVERIFY(button(p, "Pause"));
}

void TstProgressPanel::stopAllSendsRequest() {
  ProgressPanel p;
  p.setBatchActive(true);
  QSignalSpy spy(&p, &ProgressPanel::stopAllRequested);
  QTest::mouseClick(button(p, "Stop All"), Qt::LeftButton);
  QCOMPARE(spy.count(), 1);
}

void TstProgressPanel::rowStopButtonSendsJobId() {
  ProgressPanel p;
  const Job a = makeJob("/media/a.mp4"), b = makeJob("/media/b.mp4");
  p.setTotalJobs(2);
  p.addQueuedJob(a);
  p.addQueuedJob(b);
  p.setBatchActive(true);
  QSignalSpy spy(&p, &ProgressPanel::stopJobRequested);
  QPushButton *stopB = rowStopButton(p, 1);
  QVERIFY(stopB);
  QTest::mouseClick(stopB, Qt::LeftButton);
  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.at(0).at(0).toInt(), b.id);
  // A second click must not send a second request.
  QVERIFY(!stopB->isEnabled());
}

void TstProgressPanel::rowStopButtonHidesWhenJobEnds() {
  ProgressPanel p;
  const Job a = makeJob("/media/a.mp4"), b = makeJob("/media/b.mp4");
  p.setTotalJobs(2);
  p.addQueuedJob(a);
  p.addQueuedJob(b);
  p.onJobStarted(a.id, a.inputPath);
  p.onJobFinished(a.id, "/out/a.srt");
  p.onJobCancelled(b.id);
  QVERIFY(rowStopButton(p, 0)->isHidden());
  QVERIFY(rowStopButton(p, 1)->isHidden());
}

static QLabel *labelWithText(ProgressPanel &p, const QString &text) {
  for (QLabel *l : p.findChildren<QLabel *>())
    if (l->text() == text)
      return l;
  return nullptr;
}

void TstProgressPanel::warningStaysOnFinishedRow() {
  ProgressPanel p;
  const Job a = makeJob("/media/a.mp4");
  p.setTotalJobs(1);
  p.addQueuedJob(a);
  p.onJobStarted(a.id, a.inputPath);
  // The worker sends: progress 100, then the warning, then finished.
  p.onJobProgress(a.id, 100, "Complete");
  const QString warning = "3 of 10 parts repeated a token";
  p.onJobWarning(a.id, warning);
  p.onJobFinished(a.id, "/out/a.srt");
  QLabel *stage = labelWithText(p, warning);
  QVERIFY(stage);
  QVERIFY(stage->styleSheet().contains("#E0A030")); // Amber, not red.
  QCOMPARE(stage->toolTip(), warning);
  QVERIFY(labelWithText(p, "Completed")); // The job still counts as done.
}

void TstProgressPanel::allCompleteTurnsButtonsOff() {
  ProgressPanel p;
  p.setTotalJobs(1);
  p.setBatchActive(true);
  p.onPausedChanged(true);
  p.onAllComplete();
  QVERIFY(button(p, "Pause"));
  QVERIFY(!button(p, "Pause")->isEnabled());
  QVERIFY(!button(p, "Stop All")->isEnabled());
}

QTEST_MAIN(TstProgressPanel)
#include "tst_progresspanel.moc"
