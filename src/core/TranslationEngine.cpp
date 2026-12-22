#include "TranslationEngine.h"
#include "HttpJson.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>


TranslationEngine::TranslationEngine(QObject *parent) : QObject(parent) {}

void TranslationEngine::setEndpoint(const QString &url) {
  m_endpoint = url;
  while (m_endpoint.endsWith('/'))
    m_endpoint.chop(1);
}
void TranslationEngine::setApiKey(const QString &key) { m_apiKey = key; }

bool TranslationEngine::translate(QList<TranscriptSegment> &segments,
                                  const QString &sourceLang,
                                  const QString &targetLang) {
  if (segments.isEmpty())
    return true;
  emit logMessage(QString("Translating %1 segments [%2 -> %3]")
                      .arg(segments.size())
                      .arg(sourceLang)
                      .arg(targetLang));

  m_lastError.clear();
  for (int i = 0; i < segments.size(); ++i) {
    if (m_cancelCheck && m_cancelCheck()) {
      m_lastError = "Cancelled";
      emit logMessage("Translation cancelled");
      return false;
    }
    TranscriptSegment &seg = segments[i];
    QString translated;
    if (!translateText(seg.text, sourceLang, targetLang, translated)) {
      // Every request goes to the same server, so one failure means the rest
      // would fail too; stop instead of repeating the error per segment.
      emit logMessage(QString("Translation error: %1").arg(m_lastError));
      return false;
    }
    if (!translated.isEmpty())
      seg.text = translated;
    emit progress(static_cast<int>(100.0 * i / segments.size()));
  }

  emit progress(100);
  emit logMessage("Translation complete");
  return true;
}

bool TranslationEngine::translateText(const QString &text, const QString &src,
                                      const QString &tgt, QString &out) {
  const QString url = m_endpoint + "/translate";
  QJsonObject body;
  body["q"] = text;
  body["source"] = src.isEmpty() ? "auto" : src;
  body["target"] = tgt;
  body["format"] = "text";

  const Http::Result r =
      Http::post(m_net, Http::jsonRequest(url, m_apiKey, m_timeoutMs),
                 QJsonDocument(body).toJson(), m_cancelCheck);
  if (r.cancelled) {
    m_lastError = "Cancelled";
    return false;
  }
  const QJsonObject obj = r.json();
  if (r.error == QNetworkReply::NoError && obj.contains("translatedText")) {
    out = obj.value("translatedText").toString();
    return true;
  }
  if (r.server.startsWith("AirTunes")) {
    // macOS AirPlay Receiver listens on port 5000, LibreTranslate's default,
    // and answers every request with 403.
    m_lastError =
        QString("%1 is macOS AirPlay Receiver, not a translation server. Run "
                "LibreTranslate on another port (e.g. --port 5001) and set it "
                "as the API endpoint in Settings, or turn off AirPlay Receiver "
                "in System Settings > General > AirDrop & Handoff")
            .arg(m_endpoint);
  } else if (r.timedOut()) {
    m_lastError = QString("No answer from %1 in %2 s")
                      .arg(m_endpoint)
                      .arg(m_timeoutMs / 1000.0);
  } else if (obj.contains("error")) {
    m_lastError =
        QString("%1 (%2)").arg(obj.value("error").toString(), r.errorString);
  } else if (r.error != QNetworkReply::NoError) {
    m_lastError = r.errorString;
  } else {
    m_lastError = QString("Unexpected response from %1").arg(url);
  }
  return false;
}

bool TranslationEngine::checkServer() {
  m_lastError.clear();
  QNetworkRequest request(QUrl(m_endpoint + "/languages"));
  request.setTransferTimeout(qMin(m_timeoutMs, 5000));
  const Http::Result r = Http::get(m_net, request);
  if (r.ok())
    return true;
  QString reason;
  if (r.server.startsWith("AirTunes"))
    reason = "it is macOS AirPlay Receiver, not a translation server";
  else if (r.timedOut())
    reason = "no answer in 5 s";
  else
    reason = r.errorString;
  m_lastError =
      QString("Cannot use the translation server at %1 (%2). Start "
              "LibreTranslate, for example 'libretranslate --port 5001', "
              "or select the Whisper method, or turn off Translation.")
          .arg(m_endpoint, reason);
  return false;
}

QStringList TranslationEngine::supportedLanguages() {
  return {"Auto Detect",
          "English",
          "Spanish",
          "French",
          "German",
          "Italian",
          "Portuguese",
          "Russian",
          "Japanese",
          "Chinese (Simplified)",
          "Chinese (Traditional)",
          "Korean",
          "Arabic",
          "Hindi",
          "Dutch",
          "Polish",
          "Turkish",
          "Ukrainian",
          "Vietnamese",
          "Thai",
          "Indonesian",
          "Malay",
          "Swedish",
          "Norwegian",
          "Danish"};
}

QString TranslationEngine::languageCode(const QString &name) {
  static QHash<QString, QString> codes = {{"Auto Detect", "auto"},
                                          {"English", "en"},
                                          {"Spanish", "es"},
                                          {"French", "fr"},
                                          {"German", "de"},
                                          {"Italian", "it"},
                                          {"Portuguese", "pt"},
                                          {"Russian", "ru"},
                                          {"Japanese", "ja"},
                                          {"Chinese (Simplified)", "zh"},
                                          {"Chinese (Traditional)", "zh"},
                                          {"Korean", "ko"},
                                          {"Arabic", "ar"},
                                          {"Hindi", "hi"},
                                          {"Dutch", "nl"},
                                          {"Polish", "pl"},
                                          {"Turkish", "tr"},
                                          {"Ukrainian", "uk"},
                                          {"Vietnamese", "vi"},
                                          {"Thai", "th"},
                                          {"Indonesian", "id"},
                                          {"Malay", "ms"},
                                          {"Swedish", "sv"},
                                          {"Norwegian", "no"},
                                          {"Danish", "da"}};
  return codes.value(name, "en");
}
