#pragma once
// The settings that the app remembers between starts. QSettings stores them
// in the standard place of each OS: a .plist in ~/Library/Preferences on
// macOS, the registry on Windows and ~/.config on Linux. Each change is saved
// at once, so a crash does not lose it.
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QString>
#include <QVariant>

namespace AppSettings {

inline constexpr char kInputDir[] = "input/lastDir";
inline constexpr char kModelPath[] = "model/path";
inline constexpr char kFastMode[] = "model/fastMode";
inline constexpr char kFontName[] = "subtitle/font";
inline constexpr char kFontSize[] = "subtitle/size";
inline constexpr char kFontColor[] = "subtitle/color";
inline constexpr char kPosition[] = "subtitle/position";
inline constexpr char kOutline[] = "subtitle/outline";
inline constexpr char kWrapText[] = "subtitle/wrapText";
inline constexpr char kOutputDir[] = "output/dir";
inline constexpr char kEmbed[] = "output/embed";
inline constexpr char kParallel[] = "output/parallel";
inline constexpr char kTranslate[] = "translation/enabled";
inline constexpr char kTransMethod[] = "translation/method";
inline constexpr char kSourceLang[] = "translation/source";
inline constexpr char kTargetLang[] = "translation/target";
inline constexpr char kEndpoint[] = "translation/endpoint";
// The "llm" method. The app does not save the API key.
inline constexpr char kLlmEndpoint[] = "translation/llmEndpoint";
inline constexpr char kLlmModel[] = "translation/llmModel";
inline constexpr char kLlmThinkingOff[] = "translation/llmThinkingOff";

inline bool contains(const char *key) { return QSettings().contains(key); }

inline QVariant value(const char *key, const QVariant &fallback = {}) {
  return QSettings().value(key, fallback);
}

inline void setValue(const char *key, const QVariant &v) {
  QSettings s;
  s.setValue(key, v);
  s.sync(); // Write now, not later.
}

// The folder of the last Add File or Add Folder. If it no longer exists, the
// Movies folder.
inline QString lastInputDir() {
  const QString dir = value(kInputDir).toString();
  if (!dir.isEmpty() && QDir(dir).exists())
    return dir;
  return QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
}

inline void setLastInputDir(const QString &dir) { setValue(kInputDir, dir); }

} // namespace AppSettings
