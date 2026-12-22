#pragma once
#include "TranscriptionEngine.h"
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <functional>

// Translates subtitles with an OpenAI-compatible LLM server (for example
// vLLM, Ollama or llama.cpp) through POST <endpoint>/chat/completions.
//
// The translator sends kBatchSize cues in each request, as a JSON object of
// IDs, plus kContextSize earlier cues that are only for context. If an ID is
// missing in the reply, or if the reply is not JSON, it sends the missing
// cues again in two halves, down to 1 cue. The number of cues and their
// times never change. The log shows only counts, never subtitle text.
class LlmTranslator : public QObject {
  Q_OBJECT
public:
  static constexpr int kBatchSize = 25;
  static constexpr int kContextSize = 5;

  struct Stats {
    int requests = 0;
    int retries = 0;
    int untranslated = 0;
    qint64 promptTokens = 0;
    qint64 completionTokens = 0;
  };

  explicit LlmTranslator(QObject *parent = nullptr);

  // The base URL of the API, for example http://127.0.0.1:8000/v1.
  void setEndpoint(const QString &url);
  void setApiKey(const QString &key);
  void setModel(const QString &model) { m_model = model; }
  // Sends chat_template_kwargs {"enable_thinking": false}. Qwen3 models on
  // vLLM then answer without a long thinking part. Other servers can refuse
  // the unknown field, so it is off by default.
  void setThinkingOff(bool off) { m_thinkingOff = off; }
  // A request with no answer in this time fails. The default is 300 s.
  void setTimeoutMs(int ms) { m_timeoutMs = ms; }
  // The translator calls it between requests and while it waits for a
  // reply. If it returns true, the translator stops at once, and
  // translate() returns false with lastError() "Cancelled".
  void setCancelCheck(std::function<bool()> check) {
    m_cancelCheck = std::move(check);
  }

  // Asks the server for its models (GET <endpoint>/models). Returns false
  // with lastError() set if the server does not answer, or if the model is
  // not in the list. Use it before a long job.
  bool checkServer();

  // Returns false if a request fails or if a cue stays untranslated after
  // the retries. Translated cues keep their new text, the rest keep the
  // original text. sourceLang and targetLang are codes, for example "ja".
  bool translate(QList<TranscriptSegment> &segments, const QString &sourceLang,
                 const QString &targetLang);

  QString lastError() const { return m_lastError; }
  Stats stats() const { return m_stats; }

  // The English name of a language code, for example "Japanese" for "ja".
  // Returns an empty string for "auto" and for an unknown code.
  static QString languageName(const QString &code);

signals:
  void progress(int percent);
  void logMessage(const QString &msg);

private:
  // Sends one request. Returns false on an HTTP or network error, with
  // m_lastError set. A reply that is not usable JSON gives true and an
  // empty map.
  bool ask(const QList<int> &ids, const QList<TranscriptSegment> &segments,
           const QString &system, QMap<int, QString> &out);
  bool translateIds(const QList<int> &ids,
                    const QList<TranscriptSegment> &segments,
                    const QString &system, QMap<int, QString> &result);
  QNetworkRequest request(const QString &path) const;

  QNetworkAccessManager m_net;
  QString m_endpoint = "http://127.0.0.1:8000/v1";
  QString m_apiKey;
  QString m_model;
  bool m_thinkingOff = false;
  int m_timeoutMs = 300000;
  std::function<bool()> m_cancelCheck;
  QString m_lastError;
  Stats m_stats;
};
