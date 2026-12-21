#pragma once
#include "../widgets/ToggleSwitch.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFontComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QWidget>

class SettingsPanel : public QWidget {
  Q_OBJECT
public:
  explicit SettingsPanel(QWidget *parent = nullptr);

  QString selectedModelPath() const;
  QString outputDirectory() const;
  QString sourceLanguage() const;
  QString targetLanguage() const;
  bool translationEnabled() const;
  bool embedSubtitlesEnabled() const;
  bool fastModeEnabled() const;
  int parallelJobCount() const;
  QString translationEndpoint() const;
  // "libretranslate" or "whisper".
  QString translationMethod() const;
  void setModelPath(const QString &path);

  // Subtitle customizer
  QString subtitleFontName() const;
  int subtitleFontSize() const;
  QString subtitleFontColor() const;
  int subtitleOutlineThickness() const;
  int subtitleAlignment() const;
  bool wrapTextEnabled() const;

signals:
  void settingsChanged();

private slots:
  void browseOutputDir();
  void browseModels();
  void refreshModels();
  void openModelManager();
  void pickColor();

private:
  QComboBox *m_modelCombo;
  QLineEdit *m_outputDirEdit;
  QComboBox *m_srcLangCombo;
  QComboBox *m_tgtLangCombo;
  ToggleSwitch *m_translateToggle;
  QComboBox *m_methodCombo;
  ToggleSwitch *m_embedToggle;
  ToggleSwitch *m_fastModeToggle;
  QSpinBox *m_parallelSpin;
  QLineEdit *m_endpointEdit;
  QLabel *m_modelTierLabel;

  // Subtitle styling widgets
  QFontComboBox *m_fontCombo;
  QSpinBox *m_fontSizeSpin;
  QSpinBox *m_outlineSpin;
  QComboBox *m_alignCombo;
  QCheckBox *m_wrapCheck;
  QPushButton *m_colorBtn;
  QString m_currentColorHex = "FFFFFF";

  // Sets the widgets from the saved settings. A saved folder or model that
  // no longer exists is not used.
  void restoreSettings();
  // Saves each change of a widget at once.
  void connectSaving();
  void applyColor(const QString &hex);
  // True while code (not the user) changes the widgets. No save then.
  bool m_restoring = false;

  QWidget *makeCard(QWidget *content, const QString &title);
  QWidget *makeRow(QWidget *label, QWidget *control);
};
