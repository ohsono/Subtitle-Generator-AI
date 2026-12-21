// Unit tests for the settings that the app remembers between starts. The test
// stores them in a temporary INI file, not in the user's real settings, and
// QStandardPaths test mode keeps the model folder away from the real one.
#include "core/TranscriptionEngine.h"
#include "ui/AppSettings.h"
#include "ui/panels/SettingsPanel.h"
#include <QCheckBox>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class TstSettings : public QObject {
  Q_OBJECT
private slots:
  void initTestCase();
  void init();
  void userChangesSurviveRestart();
  void savedColorIsRestored();
  void missingOutputDirUsesDefault();
  void modelSelectionSurvivesRestartAndRefresh();
  void missingModelIsNotSelected();
  void lastInputDirFallsBackToMovies();
  void translationMethodSurvivesRestart();
  void wrapTextIsOnAndSurvivesRestart();

private:
  template <typename T> static T *find(SettingsPanel &p, const char *name) {
    T *w = p.findChild<T *>(name);
    if (!w)
      qFatal("widget %s not found", name);
    return w;
  }
  QString makeModel(const QString &name);

  QTemporaryDir m_settingsDir;
  QTemporaryDir m_outDir;
};

void TstSettings::initTestCase() {
  QStandardPaths::setTestModeEnabled(true);
  QCoreApplication::setOrganizationName("SubtitleGeneratorAI-test");
  QCoreApplication::setApplicationName("SubtitleGeneratorAI-test");
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                     m_settingsDir.path());
}

void TstSettings::init() {
  QSettings().clear();
  QDir(TranscriptionEngine::userModelsDir()).removeRecursively();
}

QString TstSettings::makeModel(const QString &name) {
  QDir().mkpath(TranscriptionEngine::userModelsDir());
  const QString path = TranscriptionEngine::userModelsDir() + "/" + name;
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly)) // discoverModels() looks only at the name.
    qFatal("cannot make %s", qPrintable(path));
  return path;
}

void TstSettings::userChangesSurviveRestart() {
  {
    SettingsPanel p;
    find<QLineEdit>(p, "outputDirEdit")->setText(m_outDir.path());
    find<QLineEdit>(p, "endpointEdit")->setText("http://127.0.0.1:6000");
    find<QSpinBox>(p, "fontSizeSpin")->setValue(31);
    find<QSpinBox>(p, "outlineSpin")->setValue(3);
    find<QComboBox>(p, "positionCombo")->setCurrentIndex(4);
    find<QComboBox>(p, "sourceLangCombo")->setCurrentText("Japanese");
    find<QComboBox>(p, "targetLangCombo")->setCurrentText("Spanish");
    QSpinBox *par = find<QSpinBox>(p, "parallelSpin");
    par->setValue(par->maximum());
    QFontComboBox *font = find<QFontComboBox>(p, "fontCombo");
    font->setCurrentIndex(font->count() > 1 ? 1 : 0);
    // A user click changes a switch. setChecked() is for code only.
    for (const char *name : {"embedToggle", "translateToggle", "fastModeToggle"})
      QTest::mouseClick(find<ToggleSwitch>(p, name), Qt::LeftButton);
  }
  SettingsPanel q; // A new start of the app.
  QCOMPARE(q.outputDirectory(), m_outDir.path());
  QCOMPARE(q.translationEndpoint(), QString("http://127.0.0.1:6000"));
  QCOMPARE(q.subtitleFontSize(), 31);
  QCOMPARE(q.subtitleOutlineThickness(), 3);
  QCOMPARE(find<QComboBox>(q, "positionCombo")->currentIndex(), 4);
  QCOMPARE(find<QComboBox>(q, "sourceLangCombo")->currentText(),
           QString("Japanese"));
  QCOMPARE(find<QComboBox>(q, "targetLangCombo")->currentText(),
           QString("Spanish"));
  QCOMPARE(q.parallelJobCount(), find<QSpinBox>(q, "parallelSpin")->maximum());
  QCOMPARE(q.subtitleFontName(),
           AppSettings::value(AppSettings::kFontName).toString());
  QVERIFY(!q.embedSubtitlesEnabled()); // The default is on.
  QVERIFY(q.translationEnabled());
  QVERIFY(q.fastModeEnabled());
}

void TstSettings::savedColorIsRestored() {
  AppSettings::setValue(AppSettings::kFontColor, "FFCC00");
  SettingsPanel p;
  QCOMPARE(p.subtitleFontColor(), QString("FFCC00"));
  AppSettings::setValue(AppSettings::kFontColor, "not-a-color");
  SettingsPanel q;
  QCOMPARE(q.subtitleFontColor(), QString("FFFFFF")); // The default.
}

void TstSettings::missingOutputDirUsesDefault() {
  AppSettings::setValue(AppSettings::kOutputDir, "/no/such/folder/sga");
  SettingsPanel p;
  QCOMPARE(p.outputDirectory(),
           QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
}

void TstSettings::modelSelectionSurvivesRestartAndRefresh() {
  makeModel("a-model.gguf");
  const QString b = makeModel("b-model.gguf");
  {
    SettingsPanel p;
    QComboBox *combo = find<QComboBox>(p, "modelCombo");
    QCOMPARE(combo->count(), 2);
    combo->setCurrentIndex(combo->findData(b));
  }
  SettingsPanel q;
  QCOMPARE(q.selectedModelPath(), b);
  // Refresh must keep the selected model. Before, it selected the first one.
  for (QPushButton *btn : q.findChildren<QPushButton *>())
    if (btn->text() == "Refresh")
      QTest::mouseClick(btn, Qt::LeftButton);
  QCOMPARE(q.selectedModelPath(), b);
}

void TstSettings::missingModelIsNotSelected() {
  const QString a = makeModel("a-model.gguf");
  AppSettings::setValue(AppSettings::kModelPath, "/no/such/model.gguf");
  SettingsPanel p;
  QCOMPARE(p.selectedModelPath(), a);
  QCOMPARE(find<QComboBox>(p, "modelCombo")->count(), 1);
}

void TstSettings::lastInputDirFallsBackToMovies() {
  AppSettings::setLastInputDir(m_outDir.path());
  QCOMPARE(AppSettings::lastInputDir(), m_outDir.path());
  AppSettings::setLastInputDir("/no/such/folder/sga");
  QCOMPARE(AppSettings::lastInputDir(),
           QStandardPaths::writableLocation(QStandardPaths::MoviesLocation));
}

void TstSettings::translationMethodSurvivesRestart() {
  {
    SettingsPanel p;
    QCOMPARE(p.translationMethod(), QString("libretranslate")); // Default.
    QComboBox *m = find<QComboBox>(p, "methodCombo");
    m->setCurrentIndex(m->findData("whisper"));
  }
  SettingsPanel q;
  QCOMPARE(q.translationMethod(), QString("whisper"));
}

void TstSettings::wrapTextIsOnAndSurvivesRestart() {
  {
    SettingsPanel p;
    QVERIFY(p.wrapTextEnabled()); // The default is on.
    QTest::mouseClick(find<QCheckBox>(p, "wrapTextCheck"), Qt::LeftButton);
    QVERIFY(!p.wrapTextEnabled());
  }
  SettingsPanel q;
  QVERIFY(!q.wrapTextEnabled());
}

QTEST_MAIN(TstSettings)
#include "tst_settings.moc"
