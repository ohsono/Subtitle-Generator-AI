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
  // "libretranslate", "whisper" or "llm".
  QString translationMethod() const;
  // The settings of the "llm" method.
  QString llmEndpoint() const;
  QString llmModel() const;
  // The key in the field. If the field is empty, the environment variable
  // SGA_LLM_API_KEY. The app does not save the key.
  QString llmApiKey() const;
  bool llmThinkingOff() const;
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
  // Shows the fields of the selected translation method.
  void updateMethodFields();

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
  // The fields of each method. Only the fields of the selected method show.
  QWidget *m_libreBox;
  QWidget *m_llmBox;
  QLineEdit *m_llmEndpointEdit;
  QLineEdit *m_llmModelEdit;
  QLineEdit *m_llmKeyEdit;
  QCheckBox *m_llmThinkingCheck;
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
