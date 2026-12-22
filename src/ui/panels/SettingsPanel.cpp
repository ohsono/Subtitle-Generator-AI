#include "SettingsPanel.h"
#include "../../logging/Logger.h"
#include "../AppSettings.h"
#include "../../core/TranscriptionEngine.h"
#include "../../core/TranslationEngine.h"
#include "../widgets/ModelDownloadDialog.h"
#include <QColorDialog>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QStandardPaths>
#include <QThread>
#include <QVBoxLayout>

static QFrame *makeDivider(QWidget *parent) {
  auto *d = new QFrame(parent);
  d->setObjectName("divider");
  return d;
}

// Builds a consistent "label : control" form row so every settings row shares
// the same label column width and controls align vertically down the card.
// When expand is true the control fills the remaining width (combos, line
// edits); otherwise it keeps its natural size and is pushed to the right
// (toggles, spin boxes).
static QHBoxLayout *formRow(QWidget *parent, const QString &labelText,
                            QWidget *control, bool expand) {
  auto *row = new QHBoxLayout();
  row->setSpacing(12);
  auto *lbl = new QLabel(labelText, parent);
  lbl->setMinimumWidth(130);
  lbl->setStyleSheet("color:#B0B0B0; font-size:9pt;");
  row->addWidget(lbl, 0);
  if (expand) {
    row->addWidget(control, 1);
  } else {
    row->addStretch();
    row->addWidget(control, 0);
  }
  return row;
}

SettingsPanel::SettingsPanel(QWidget *parent) : QWidget(parent) {
  auto *scroll = new QScrollArea(this);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  auto *root = new QWidget(scroll);
  auto *vl = new QVBoxLayout(root);
  vl->setContentsMargins(16, 16, 16, 24);
  vl->setSpacing(16);

  auto *title = new QLabel("Global Settings & Configuration", root);
  title->setStyleSheet("color:#FFFFFF; font-size:12pt; font-weight:bold; "
                       "letter-spacing: 0.5px; margin-bottom: 5px;");
  vl->addWidget(title);

  {
    auto *card = new QFrame(root);
    card->setObjectName("settingsCard");
    card->setStyleSheet("QFrame#settingsCard{background:#161616;border:1px solid "
                        "#2D2D2D;border-radius:10px;}");
    auto *cl = new QVBoxLayout(card);
    cl->setContentsMargins(18, 16, 18, 16);
    cl->setSpacing(12);

    auto *ct = new QLabel("Transcription Model Preferences", card);
    ct->setStyleSheet("color:#A0A0A0; font-size:8pt; letter-spacing:1px; "
                      "font-weight:bold; text-transform:uppercase;");
    cl->addWidget(ct);
    cl->addWidget(makeDivider(card));

    m_modelCombo = new QComboBox(card);
    m_modelCombo->setObjectName("modelCombo");
    connect(m_modelCombo, &QComboBox::currentIndexChanged, [this] {
      QString path = m_modelCombo->currentData().toString();
      m_modelTierLabel->setText(
          path.isEmpty() ? ""
                         : "Tier: " + TranscriptionEngine::modelTier(path));
      if (!m_restoring && !path.isEmpty())
        AppSettings::setValue(AppSettings::kModelPath, path);
      emit settingsChanged();
    });
    m_modelCombo->setToolTip(
        "Select the local AI model (Whisper or Cohere Transcribe 2, GGUF) for "
        "audio transcription.");

    auto *refreshBtn = new QPushButton("Refresh", card);
    refreshBtn->setObjectName("secondaryBtn");
    refreshBtn->setToolTip("Refresh model list");
    connect(refreshBtn, &QPushButton::clicked, this,
            &SettingsPanel::refreshModels);

    auto *browseBtn = new QPushButton("Browse", card);
    browseBtn->setObjectName("secondaryBtn");
    connect(browseBtn, &QPushButton::clicked, this,
            &SettingsPanel::browseModels);

    {
      auto *modelWrap = new QWidget(card);
      auto *modelHl = new QHBoxLayout(modelWrap);
      modelHl->setContentsMargins(0, 0, 0, 0);
      modelHl->setSpacing(8);
      modelHl->addWidget(m_modelCombo, 1);
      modelHl->addWidget(refreshBtn, 0);
      modelHl->addWidget(browseBtn, 0);
      cl->addLayout(formRow(card, "AI Model:", modelWrap, true));
    }

    auto *getModelsRow = new QHBoxLayout();
    auto *getModelsBtn = new QPushButton("Get Models", card);
    getModelsBtn->setObjectName("primaryBtn");
    getModelsBtn->setToolTip(
        "Open the Model Manager to download Whisper and Cohere Transcribe models");
    getModelsBtn->setStyleSheet("QPushButton#primaryBtn { font-size:8.5pt; "
                                "padding:5px 14px; min-height:26px; }");
    connect(getModelsBtn, &QPushButton::clicked, this,
            &SettingsPanel::openModelManager);
    getModelsRow->addWidget(getModelsBtn);
    getModelsRow->addStretch();
    cl->addLayout(getModelsRow);

    auto *dlHint = new QLabel(
        "Model Manager detects your system RAM and recommends the best model.",
        card);
    dlHint->setStyleSheet("color:#6E6E6E; font-size:8pt;");
    dlHint->setWordWrap(true);
    cl->addWidget(dlHint);

    m_modelTierLabel = new QLabel("", card);
    m_modelTierLabel->setStyleSheet("color:#8A8A8A; font-size:8pt;");
    cl->addWidget(m_modelTierLabel);

    m_fastModeToggle = new ToggleSwitch(card);
    m_fastModeToggle->setObjectName("fastModeToggle");
    m_fastModeToggle->setToolTip(
        "No effect with the current engine (transcribe.cpp has no beam "
        "search). For faster runs, select a smaller model.");
    cl->addLayout(formRow(card, "Generation Mode:", m_fastModeToggle, false));

    auto *hint = new QLabel("Generation Mode has no effect at this time. For "
                            "speed, select a 'Fast' model (tiny, base, "
                            "Cohere Nano).",
                            card);
    hint->setStyleSheet("color:#6E6E6E; font-size:8pt;");
    hint->setWordWrap(true);
    cl->addWidget(hint);

    vl->addWidget(card);
  }

  {
    auto *card = new QFrame(root);
    card->setObjectName("settingsCard");
    card->setStyleSheet("QFrame#settingsCard{background:#161616;border:1px solid "
                        "#2D2D2D;border-radius:10px;}");
    auto *cl = new QVBoxLayout(card);
    cl->setContentsMargins(18, 16, 18, 16);
    cl->setSpacing(12);

    auto *ct = new QLabel("Subtitle Appearance", card);
    ct->setStyleSheet("color:#A0A0A0; font-size:8pt; letter-spacing:1px; "
                      "font-weight:bold; text-transform:uppercase;");
    cl->addWidget(ct);
    cl->addWidget(makeDivider(card));

    m_fontCombo = new QFontComboBox(card);
    m_fontCombo->setObjectName("fontCombo");
    m_fontCombo->setCurrentFont(QFont("Arial"));
    cl->addLayout(formRow(card, "Font:", m_fontCombo, true));

    m_fontSizeSpin = new QSpinBox(card);
    m_fontSizeSpin->setObjectName("fontSizeSpin");
    m_fontSizeSpin->setRange(8, 120);
    m_fontSizeSpin->setValue(10);
    m_fontSizeSpin->setFixedWidth(90);
    cl->addLayout(formRow(card, "Size:", m_fontSizeSpin, false));

    m_colorBtn = new QPushButton("Pick Color", card);
    m_colorBtn->setObjectName("colorButton");
    m_colorBtn->setFixedWidth(120);
    m_colorBtn->setMinimumHeight(28);
    m_colorBtn->setStyleSheet(
        "background-color:#FFFFFF; color:#000000; border:1px solid #3A3A3A; "
        "border-radius:6px; font-weight:600;");
    connect(m_colorBtn, &QPushButton::clicked, this, &SettingsPanel::pickColor);
    cl->addLayout(formRow(card, "Color:", m_colorBtn, false));

    m_alignCombo = new QComboBox(card);
    m_alignCombo->setObjectName("positionCombo");
    m_alignCombo->addItems({"Bottom Center", "Bottom Left", "Bottom Right",
                            "Top Center", "Top Left", "Top Right", "Center",
                            "Center Left", "Center Right"});
    cl->addLayout(formRow(card, "Position:", m_alignCombo, true));

    m_outlineSpin = new QSpinBox(card);
    m_outlineSpin->setObjectName("outlineSpin");
    m_outlineSpin->setRange(0, 10);
    m_outlineSpin->setValue(1);
    m_outlineSpin->setFixedWidth(90);
    m_outlineSpin->setToolTip(
        "Thickness of the text border shadow/outline in pixels.");
    cl->addLayout(formRow(card, "Outline Thickness:", m_outlineSpin, false));

    m_wrapCheck = new QCheckBox("Wrap text to fit the frame", card);
    m_wrapCheck->setObjectName("wrapTextCheck");
    m_wrapCheck->setChecked(true);
    m_wrapCheck->setStyleSheet("color:#B0B0B0; font-size:9pt;");
    m_wrapCheck->setToolTip(
        "Each line has a maximum of 42 Latin or 21 CJK characters, and each "
        "subtitle has a maximum of 2 lines. The lines then fit the frame in a "
        "video player, also with a large font.");
    cl->addWidget(m_wrapCheck);

    vl->addWidget(card);
  }

  {
    auto *card = new QFrame(root);
    card->setObjectName("settingsCard");
    card->setStyleSheet("QFrame#settingsCard{background:#161616;border:1px solid "
                        "#2D2D2D;border-radius:10px;}");
    auto *cl = new QVBoxLayout(card);
    cl->setContentsMargins(18, 16, 18, 16);
    cl->setSpacing(12);

    auto *ct = new QLabel("Export Profile", card);
    ct->setStyleSheet("color:#A0A0A0; font-size:8pt; letter-spacing:1px; "
                      "font-weight:bold; text-transform:uppercase;");
    cl->addWidget(ct);
    cl->addWidget(makeDivider(card));

    m_outputDirEdit = new QLineEdit(card);
    m_outputDirEdit->setObjectName("outputDirEdit");
    m_outputDirEdit->setPlaceholderText("Select output directory...");
    m_outputDirEdit->setText(
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
    auto *obtn = new QPushButton("Browse", card);
    obtn->setObjectName("secondaryBtn");
    connect(obtn, &QPushButton::clicked, this, &SettingsPanel::browseOutputDir);
    {
      auto *outWrap = new QWidget(card);
      auto *outHl = new QHBoxLayout(outWrap);
      outHl->setContentsMargins(0, 0, 0, 0);
      outHl->setSpacing(8);
      outHl->addWidget(m_outputDirEdit, 1);
      outHl->addWidget(obtn, 0);
      cl->addLayout(formRow(card, "Output Dir:", outWrap, true));
    }

    m_embedToggle = new ToggleSwitch(card);
    m_embedToggle->setObjectName("embedToggle");
    m_embedToggle->setChecked(true);
    cl->addLayout(formRow(card, "Embed Subs:", m_embedToggle, false));

    m_parallelSpin = new QSpinBox(card);
    m_parallelSpin->setObjectName("parallelSpin");
    m_parallelSpin->setToolTip("Number of videos to process concurrently. "
                               "Increasing this requires more RAM.");
    m_parallelSpin->setRange(1, QThread::idealThreadCount());
    m_parallelSpin->setValue(1);
    m_parallelSpin->setFixedWidth(90);
    cl->addLayout(formRow(card, "Parallel Pipelines:", m_parallelSpin, false));

    vl->addWidget(card);
  }

  {
    auto *card = new QFrame(root);
    card->setObjectName("settingsCard");
    card->setStyleSheet("QFrame#settingsCard{background:#161616;border:1px solid "
                        "#2D2D2D;border-radius:10px;}");
    auto *cl = new QVBoxLayout(card);
    cl->setContentsMargins(18, 16, 18, 16);
    cl->setSpacing(12);

    auto *ct = new QLabel("Translation Rules", card);
    ct->setStyleSheet("color:#A0A0A0; font-size:8pt; letter-spacing:1px; "
                      "font-weight:bold; text-transform:uppercase;");
    cl->addWidget(ct);
    cl->addWidget(makeDivider(card));

    m_translateToggle = new ToggleSwitch(card);
    m_translateToggle->setObjectName("translateToggle");
    cl->addLayout(formRow(card, "Enable:", m_translateToggle, false));

    m_methodCombo = new QComboBox(card);
    m_methodCombo->setObjectName("methodCombo");
    m_methodCombo->addItem("LibreTranslate server", "libretranslate");
    m_methodCombo->addItem("Whisper (speech to English)", "whisper");
    m_methodCombo->addItem("LLM server (OpenAI-compatible)", "llm");
    m_methodCombo->setToolTip(
        "LibreTranslate: the app sends the text of each cue to the server at "
        "the API Endpoint. Any target language that the server has.\n"
        "Whisper: a multilingual Whisper model translates the speech to "
        "English. No server. Target English only.\n"
        "LLM server: the app sends 25 cues in each request to an "
        "OpenAI-compatible server (vLLM, Ollama, llama.cpp).");
    cl->addLayout(formRow(card, "Method:", m_methodCombo, true));

    m_srcLangCombo = new QComboBox(card);
    m_srcLangCombo->setObjectName("sourceLangCombo");
    for (const QString &lang : TranslationEngine::supportedLanguages())
      m_srcLangCombo->addItem(lang);
    cl->addLayout(formRow(card, "Source Lang:", m_srcLangCombo, true));

    m_tgtLangCombo = new QComboBox(card);
    m_tgtLangCombo->setObjectName("targetLangCombo");
    for (const QString &lang : TranslationEngine::supportedLanguages())
      m_tgtLangCombo->addItem(lang);
    m_tgtLangCombo->setCurrentText("English");
    cl->addLayout(formRow(card, "Target Lang:", m_tgtLangCombo, true));

    m_libreBox = new QWidget(card);
    m_libreBox->setObjectName("libreTranslateBox");
    auto *libreLayout = new QVBoxLayout(m_libreBox);
    libreLayout->setContentsMargins(0, 0, 0, 0);
    m_endpointEdit = new QLineEdit(m_libreBox);
    m_endpointEdit->setObjectName("endpointEdit");
    m_endpointEdit->setPlaceholderText("http://127.0.0.1:5001");
    m_endpointEdit->setText("http://127.0.0.1:5001");
    libreLayout->addLayout(
        formRow(m_libreBox, "API Endpoint:", m_endpointEdit, true));
    cl->addWidget(m_libreBox);

    m_llmBox = new QWidget(card);
    m_llmBox->setObjectName("llmBox");
    auto *llmLayout = new QVBoxLayout(m_llmBox);
    llmLayout->setContentsMargins(0, 0, 0, 0);
    llmLayout->setSpacing(12);
    m_llmEndpointEdit = new QLineEdit(m_llmBox);
    m_llmEndpointEdit->setObjectName("llmEndpointEdit");
    m_llmEndpointEdit->setPlaceholderText("http://127.0.0.1:8000/v1");
    m_llmEndpointEdit->setText("http://127.0.0.1:8000/v1");
    m_llmEndpointEdit->setToolTip("The base URL of the API, with /v1. "
                                  "Ollama: http://127.0.0.1:11434/v1");
    llmLayout->addLayout(
        formRow(m_llmBox, "LLM Endpoint:", m_llmEndpointEdit, true));
    m_llmModelEdit = new QLineEdit(m_llmBox);
    m_llmModelEdit->setObjectName("llmModelEdit");
    m_llmModelEdit->setPlaceholderText("a name from GET /v1/models");
    llmLayout->addLayout(formRow(m_llmBox, "Model:", m_llmModelEdit, true));
    m_llmKeyEdit = new QLineEdit(m_llmBox);
    m_llmKeyEdit->setObjectName("llmApiKeyEdit");
    m_llmKeyEdit->setEchoMode(QLineEdit::Password);
    m_llmKeyEdit->setPlaceholderText("empty: SGA_LLM_API_KEY or no key");
    m_llmKeyEdit->setToolTip(
        "The app does not save the key. If the field is empty, the app uses "
        "the environment variable SGA_LLM_API_KEY.");
    llmLayout->addLayout(formRow(m_llmBox, "API Key:", m_llmKeyEdit, true));
    m_llmThinkingCheck = new QCheckBox("Turn off model thinking", m_llmBox);
    m_llmThinkingCheck->setObjectName("llmThinkingCheck");
    m_llmThinkingCheck->setChecked(true);
    m_llmThinkingCheck->setToolTip(
        "Sends chat_template_kwargs {\"enable_thinking\": false}. Qwen3 models "
        "then answer fast. Clear it if the server refuses the field.");
    llmLayout->addWidget(m_llmThinkingCheck);
    cl->addWidget(m_llmBox);
    connect(m_methodCombo, &QComboBox::currentIndexChanged, this,
            &SettingsPanel::updateMethodFields);
    updateMethodFields();

    auto *hint = new QLabel(
        "LibreTranslate method: start a LibreTranslate server, e.g. "
        "libretranslate --port 5001 (port 5000 is taken by AirPlay on macOS). "
        "Whisper method: select a multilingual Whisper model (not .en) and "
        "the target English. It needs no server. "
        "LLM method: start an OpenAI-compatible server, for example vLLM or "
        "Ollama, and set its endpoint and model.",
        card);
    hint->setStyleSheet("color:#6E6E6E; font-size:8pt;");
    hint->setWordWrap(true);
    cl->addWidget(hint);

    vl->addWidget(card);
  }

  vl->addStretch();
  scroll->setWidget(root);

  auto *outerVl = new QVBoxLayout(this);
  outerVl->setContentsMargins(0, 0, 0, 0);
  outerVl->addWidget(scroll);

  refreshModels();
  restoreSettings();
  connectSaving();
}

void SettingsPanel::restoreSettings() {
  using namespace AppSettings;
  QScopedValueRollback<bool> guard(m_restoring, true);

  // refreshModels() already selected the saved model when the model folders
  // have it. A model that the user selected with Browse is in another folder.
  const QString model = value(kModelPath).toString();
  if (!model.isEmpty() && selectedModelPath() != model) {
    if (QFileInfo::exists(model))
      setModelPath(model);
    else
      LOG_INFO(QString("The saved model %1 no longer exists. Select a model.")
                   .arg(model));
  }

  m_fastModeToggle->setChecked(value(kFastMode, false).toBool());
  if (contains(kFontName))
    m_fontCombo->setCurrentFont(QFont(value(kFontName).toString()));
  m_fontSizeSpin->setValue(value(kFontSize, m_fontSizeSpin->value()).toInt());
  applyColor(value(kFontColor, m_currentColorHex).toString());
  const int pos = value(kPosition, 0).toInt();
  if (pos >= 0 && pos < m_alignCombo->count())
    m_alignCombo->setCurrentIndex(pos);
  m_outlineSpin->setValue(value(kOutline, m_outlineSpin->value()).toInt());
  m_wrapCheck->setChecked(value(kWrapText, m_wrapCheck->isChecked()).toBool());

  const QString outDir = value(kOutputDir).toString();
  if (!outDir.isEmpty()) {
    if (QDir(outDir).exists())
      m_outputDirEdit->setText(outDir);
    else
      LOG_INFO(QString("The saved output folder %1 no longer exists. Using %2.")
                   .arg(outDir, m_outputDirEdit->text()));
  }
  m_embedToggle->setChecked(value(kEmbed, m_embedToggle->isChecked()).toBool());
  m_parallelSpin->setValue(value(kParallel, m_parallelSpin->value()).toInt());

  m_translateToggle->setChecked(value(kTranslate, false).toBool());
  const int method = m_methodCombo->findData(value(kTransMethod).toString());
  if (method >= 0)
    m_methodCombo->setCurrentIndex(method);
  const std::pair<QComboBox *, const char *> langs[] = {
      {m_srcLangCombo, kSourceLang}, {m_tgtLangCombo, kTargetLang}};
  for (const auto &[combo, key] : langs) {
    const int i = combo->findText(value(key).toString());
    if (i >= 0)
      combo->setCurrentIndex(i);
  }
  if (contains(kEndpoint))
    m_endpointEdit->setText(value(kEndpoint).toString());
  if (contains(kLlmEndpoint))
    m_llmEndpointEdit->setText(value(kLlmEndpoint).toString());
  m_llmModelEdit->setText(value(kLlmModel).toString());
  m_llmThinkingCheck->setChecked(
      value(kLlmThinkingOff, m_llmThinkingCheck->isChecked()).toBool());
}

void SettingsPanel::updateMethodFields() {
  const QString method = translationMethod();
  m_libreBox->setVisible(method == "libretranslate");
  m_llmBox->setVisible(method == "llm");
}

void SettingsPanel::connectSaving() {
  using namespace AppSettings;
  // Each lambda saves one value. m_restoring stops a save while code, not
  // the user, changes a widget.
  auto save = [this](const char *key) {
    return [this, key](const QVariant &v) {
      if (!m_restoring)
        AppSettings::setValue(key, v);
    };
  };
  connect(m_fastModeToggle, &ToggleSwitch::toggled, this, save(kFastMode));
  connect(m_fontCombo, &QFontComboBox::currentFontChanged, this,
          [s = save(kFontName)](const QFont &f) { s(f.family()); });
  connect(m_fontSizeSpin, &QSpinBox::valueChanged, this, save(kFontSize));
  connect(m_alignCombo, &QComboBox::currentIndexChanged, this, save(kPosition));
  connect(m_outlineSpin, &QSpinBox::valueChanged, this, save(kOutline));
  connect(m_wrapCheck, &QCheckBox::toggled, this, save(kWrapText));
  connect(m_outputDirEdit, &QLineEdit::textChanged, this, save(kOutputDir));
  connect(m_embedToggle, &ToggleSwitch::toggled, this, save(kEmbed));
  connect(m_parallelSpin, &QSpinBox::valueChanged, this, save(kParallel));
  connect(m_translateToggle, &ToggleSwitch::toggled, this, save(kTranslate));
  connect(m_methodCombo, &QComboBox::currentIndexChanged, this,
          [this, s = save(kTransMethod)] { s(m_methodCombo->currentData()); });
  connect(m_srcLangCombo, &QComboBox::currentTextChanged, this,
          save(kSourceLang));
  connect(m_tgtLangCombo, &QComboBox::currentTextChanged, this,
          save(kTargetLang));
  connect(m_endpointEdit, &QLineEdit::textChanged, this, save(kEndpoint));
  connect(m_llmEndpointEdit, &QLineEdit::textChanged, this,
          save(kLlmEndpoint));
  connect(m_llmModelEdit, &QLineEdit::textChanged, this, save(kLlmModel));
  connect(m_llmThinkingCheck, &QCheckBox::toggled, this,
          save(kLlmThinkingOff));
  // The API key is not saved.
}

void SettingsPanel::applyColor(const QString &hex) {
  const QColor color("#" + hex);
  if (!color.isValid())
    return;
  m_currentColorHex = color.name().remove('#').toUpper();
  const QString textCol = color.lightness() < 128 ? "white" : "black";
  m_colorBtn->setStyleSheet(
      QString("background-color: %1; color: %2; border: 1px solid #ccc;")
          .arg(color.name())
          .arg(textCol));
}

void SettingsPanel::browseOutputDir() {
  QString dir = QFileDialog::getExistingDirectory(
      this, "Select Output Directory", m_outputDirEdit->text());
  if (!dir.isEmpty())
    m_outputDirEdit->setText(dir);
}

void SettingsPanel::browseModels() {
  QString path = QFileDialog::getOpenFileName(
      this, "Select Model File", TranscriptionEngine::userModelsDir(),
      "Model Files (*.gguf);;All Files (*)");
  if (!path.isEmpty()) {
    m_modelCombo->insertItem(0, QFileInfo(path).fileName(), path);
    m_modelCombo->setCurrentIndex(0);
  }
}

void SettingsPanel::refreshModels() {
  // Keep the selected model, or at the first call, select the saved model.
  QString keep = m_modelCombo->currentData().toString();
  if (keep.isEmpty())
    keep = AppSettings::value(AppSettings::kModelPath).toString();
  QScopedValueRollback<bool> guard(m_restoring, true);
  m_modelCombo->clear();
  QStringList models = TranscriptionEngine::discoverModels();
  // Log the old whisper.cpp files only once in each run of the app.
  static bool legacyLogged = false;
  const QStringList legacy = TranscriptionEngine::discoverLegacyModels();
  if (!legacy.isEmpty() && !legacyLogged) {
    legacyLogged = true;
    LOG_WARN(QString("Found %1 old whisper.cpp model file(s) (*.bin), for "
                     "example %2. The app now loads only GGUF models. "
                     "Download the GGUF version with 'Get Models'. The old "
                     "files were not changed.")
                 .arg(legacy.size())
                 .arg(QFileInfo(legacy.first()).fileName()));
  }
  if (models.isEmpty()) {
    m_modelCombo->addItem("No models found - click 'Get Models'", "");
  } else {
    for (const QString &m : models)
      m_modelCombo->addItem(QFileInfo(m).fileName(), m);
    const int i = m_modelCombo->findData(keep);
    if (i >= 0)
      m_modelCombo->setCurrentIndex(i);
  }
}

void SettingsPanel::openModelManager() {
  ModelDownloadDialog dlg(TranscriptionEngine::userModelsDir(), this);
  dlg.exec();
  refreshModels();
  if (!dlg.lastDownloadedPath().isEmpty())
    setModelPath(dlg.lastDownloadedPath());
}

void SettingsPanel::setModelPath(const QString &path) {
  for (int i = 0; i < m_modelCombo->count(); ++i) {
    if (m_modelCombo->itemData(i).toString() == path) {
      m_modelCombo->setCurrentIndex(i);
      return;
    }
  }
  m_modelCombo->insertItem(0, QFileInfo(path).fileName(), path);
  m_modelCombo->setCurrentIndex(0);
}

void SettingsPanel::pickColor() {
  QColor color = QColorDialog::getColor(QColor("#" + m_currentColorHex), this,
                                        "Select Subtitle Color");
  if (color.isValid()) {
    applyColor(color.name().remove('#'));
    AppSettings::setValue(AppSettings::kFontColor, m_currentColorHex);
    emit settingsChanged();
  }
}

QString SettingsPanel::selectedModelPath() const {
  return m_modelCombo->currentData().toString();
}
QString SettingsPanel::outputDirectory() const {
  return m_outputDirEdit->text();
}
QString SettingsPanel::sourceLanguage() const {
  return TranslationEngine::languageCode(m_srcLangCombo->currentText());
}
QString SettingsPanel::targetLanguage() const {
  // The combo stores display names (no per-item data), so resolve the code the
  // same way sourceLanguage() does. Using currentData() here always returned an
  // empty string, which silently disabled translation downstream.
  return TranslationEngine::languageCode(m_tgtLangCombo->currentText());
}

bool SettingsPanel::translationEnabled() const {
  return m_translateToggle->isChecked();
}

bool SettingsPanel::embedSubtitlesEnabled() const {
  return m_embedToggle->isChecked();
}

bool SettingsPanel::fastModeEnabled() const {
  return m_fastModeToggle->isChecked();
}

int SettingsPanel::parallelJobCount() const { return m_parallelSpin->value(); }

QString SettingsPanel::translationMethod() const {
  return m_methodCombo->currentData().toString();
}

QString SettingsPanel::llmEndpoint() const {
  return m_llmEndpointEdit->text().trimmed();
}
QString SettingsPanel::llmModel() const {
  return m_llmModelEdit->text().trimmed();
}
QString SettingsPanel::llmApiKey() const {
  const QString typed = m_llmKeyEdit->text().trimmed();
  return typed.isEmpty() ? qEnvironmentVariable("SGA_LLM_API_KEY").trimmed()
                         : typed;
}
bool SettingsPanel::llmThinkingOff() const {
  return m_llmThinkingCheck->isChecked();
}

QString SettingsPanel::translationEndpoint() const {
  return m_endpointEdit->text();
}

QString SettingsPanel::subtitleFontName() const {
  return m_fontCombo->currentFont().family();
}

int SettingsPanel::subtitleFontSize() const { return m_fontSizeSpin->value(); }

QString SettingsPanel::subtitleFontColor() const { return m_currentColorHex; }

int SettingsPanel::subtitleOutlineThickness() const {
  return m_outlineSpin->value();
}

bool SettingsPanel::wrapTextEnabled() const { return m_wrapCheck->isChecked(); }

int SettingsPanel::subtitleAlignment() const {
  switch (m_alignCombo->currentIndex()) {
  case 0:
    return 2; // Bottom Center
  case 1:
    return 1; // Bottom Left
  case 2:
    return 3; // Bottom Right
  case 3:
    return 8; // Top Center
  case 4:
    return 7; // Top Left
  case 5:
    return 9; // Top Right
  case 6:
    return 5; // Center
  case 7:
    return 4; // Center Left
  case 8:
    return 6; // Center Right
  default:
    return 2;
  }
}
