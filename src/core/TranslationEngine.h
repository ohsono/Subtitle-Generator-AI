#pragma once
#include "TranscriptionEngine.h"
#include <QNetworkAccessManager>
#include <QObject>
#include <functional>
#include <QString>
#include <QStringList>


class TranslationEngine : public QObject {
  Q_OBJECT
public:
  explicit TranslationEngine(QObject *parent = nullptr);

  void setEndpoint(const QString &url);
  void setApiKey(const QString &key);
  // A request with no answer in this time fails. The default is 30 s.
  void setTimeoutMs(int ms) { m_timeoutMs = ms; }
  // The translator calls it between requests and while it waits for a
  // reply. If it returns true, the translator stops at once, and
  // translate() returns false with lastError() "Cancelled".
  void setCancelCheck(std::function<bool()> check) {
    m_cancelCheck = std::move(check);
  }

  // Asks the server for its languages (GET /languages). Returns false with
  // lastError() set if it does not answer. Use it before a long job, so a
  // missing server shows at the start and not after the transcription.
  bool checkServer();

  // Stops at the first failed request and returns false; segments already
  // translated keep their new text, the rest keep the original.
  bool translate(QList<TranscriptSegment> &segments, const QString &sourceLang,
                 const QString &targetLang);
  QString lastError() const { return m_lastError; }

  static QStringList supportedLanguages();
  static QString languageCode(const QString &name);

signals:
  void progress(int percent);
  void logMessage(const QString &msg);

private:
  bool translateText(const QString &text, const QString &src,
                     const QString &tgt, QString &out);

  QNetworkAccessManager m_net;
  QString m_endpoint = "http://127.0.0.1:5001";
  QString m_apiKey;
  QString m_lastError;
  int m_timeoutMs = 30000;
  std::function<bool()> m_cancelCheck;
};
