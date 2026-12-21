#pragma once
#include "../widgets/CircularProgressWidget.h"
#include "../widgets/JobListWidget.h"
#include <QElapsedTimer>
#include <QHash>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QWidget>

class ProgressPanel : public QWidget {
  Q_OBJECT
public:
  explicit ProgressPanel(QWidget *parent = nullptr);

  void reset();
  void setTotalJobs(int count);
  // Shows a job as "Queued" before it starts, so the user can stop it.
  void addQueuedJob(const Job &job);
  // Turns the Pause/Resume and Stop All buttons on or off.
  void setBatchActive(bool active);

signals:
  void pauseRequested();
  void resumeRequested();
  void stopAllRequested();
  void stopJobRequested(int jobId);

public slots:
  void onJobStarted(int jobId, const QString &filePath);
  void onJobProgress(int jobId, int percent, const QString &stage);
  void onJobFinished(int jobId, const QString &output);
  void onJobFailed(int jobId, const QString &error);
  void onJobWarning(int jobId, const QString &message);
  void onJobCancelled(int jobId);
  void onPausedChanged(bool paused);
  void onAllComplete();

private:
  void updateOverallProgress();

  JobListWidget *m_jobList;
  CircularProgressWidget *m_overallCircle;
  QProgressBar *m_overallBar;
  QLabel *m_overallLabel;
  QLabel *m_completedLabel;
  QLabel *m_failedLabel;
  QLabel *m_activeLabel;
  QLabel *m_etaLabel;
  QPushButton *m_pauseBtn;
  QPushButton *m_stopAllBtn;

  int m_totalJobs = 0;
  int m_completedJobs = 0;
  int m_failedJobs = 0;
  int m_cancelledJobs = 0;
  bool m_paused = false;
  QElapsedTimer m_jobTimer;
  // Latest percent of each job still running, for overall progress and ETA
  QHash<int, int> m_activePercent;
};
