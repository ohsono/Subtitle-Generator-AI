#include "core/TranscriptionEngine.h"
#include "logging/Logger.h"
#include "ui/MainWindow.h"
#include <QApplication>
#include <QCoreApplication>
#include <QDir>


int main(int argc, char *argv[]) {
  QApplication::setHighDpiScaleFactorRoundingPolicy(
      Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

  QApplication app(argc, argv);
  app.setApplicationName("SubtitleGeneratorAI");
  app.setApplicationVersion("2.0");
  app.setOrganizationName("SubtitleGeneratorAI");
  app.setWindowIcon(QIcon(":/icons/app.png"));
  app.setStyle("Fusion");

  QDir::setCurrent(QCoreApplication::applicationDirPath());

  QDir(TranscriptionEngine::userModelsDir()).mkpath(".");
#ifdef Q_OS_MACOS
  // Do not write next to the program. In an .app bundle that folder is
  // sealed by the code signature, and a new file there breaks the seal.
  const QString logDir = QDir::homePath() + "/Library/Logs/SubtitleGeneratorAI";
#else
  QDir(QCoreApplication::applicationDirPath() + "/bin").mkpath(".");
  const QString logDir = QCoreApplication::applicationDirPath() + "/logs";
#endif
  QDir(logDir).mkpath(".");
  Logger::instance()->setLogToFile(true, logDir + "/app.log");
  Logger::instance()->setLogLevel(LogLevel::Debug);

  MainWindow window;
  window.show();

  return app.exec();
}
