#pragma once
#include "../../pipeline/Job.h"
#include <QLabel>
#include <QListWidget>
#include <QMap>
#include <QProgressBar>
#include <QPushButton>
#include <QWidget>

class JobListItem : public QWidget {
  Q_OBJECT
public:
  explicit JobListItem(const Job &job, QWidget *parent = nullptr);
  void updateProgress(int percent, const QString &stage);
  void setStatus(JobStatus status);
  void setError(const QString &error);
  // Shows that a stop request is sent and the job has not stopped yet.
  void setStopping();
  int jobId() const;

signals:
  void stopRequested(int jobId);

private:
  int m_jobId;
  QLabel *m_nameLabel;
  QLabel *m_statusLabel;
  QLabel *m_stageLabel;
  QProgressBar *m_bar;
  QPushButton *m_stopBtn;
};

class JobListWidget : public QWidget {
  Q_OBJECT
public:
  explicit JobListWidget(QWidget *parent = nullptr);

  void addJob(const Job &job);
  void updateJobProgress(int jobId, int percent, const QString &stage);
  void updateJobStatus(int jobId, JobStatus status);
  void setJobError(int jobId, const QString &error);
  void setJobStopping(int jobId);
  bool hasJob(int jobId) const;
  void clearAll();
  int jobCount() const;

signals:
  void removeJobRequested(int jobId);
  void stopJobRequested(int jobId);

private:
  QListWidget *m_list;
  QMap<int, QListWidgetItem *> m_itemMap;
  QMap<int, JobListItem *> m_widgetMap;
};
