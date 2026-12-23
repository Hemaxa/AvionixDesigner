// FpgaStreamingPanel - панель выбора способа загрузки пакетов ПЛИС.

#include "FpgaStreamingPanel.h"

#include "BitParser.h"
#include "ProjectManager.h"
#include "FpgaSchemaRegistry.h"
#include "FlowLayout.h"
#include "ThreeDViewObject.h"
#include "fpga/model/Layer3dFormat.h"
#include "fpga/packets/FpgaPacketCompiler.h"
#include "fpga/FpgaProjectPacketBuilder.h"
#include "fpga/transport/FpgaPacketDump.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QLineEdit>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSerialPortInfo>
#include "ApplicationSettings.h"
#include <QSpinBox>
#include "ExpressionSpinBox.h"
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QSize>
#include <QSizePolicy>

namespace {
constexpr int kDefaultUartBaudRate = 115200;
constexpr int kDefaultUartIntervalMs = 20;
constexpr int kMinimumUartIntervalMs = 0;
constexpr int kMaximumUartIntervalMs = 60000;
constexpr int kConfigurationDialogMinWidth = 500;

QToolButton* createIconButton(
    const QString &iconPath,
    const QString &toolTip,
    QWidget *parent,
    bool checkable = false,
    const QKeySequence &shortcut = {}
)
{
    auto *button = new QToolButton(parent);
    button->setObjectName(QStringLiteral("SettingsToolButton"));
    button->setIcon(QIcon(iconPath));
    button->setToolTip(shortcut.isEmpty() ? toolTip : QStringLiteral("%1 (%2)").arg(toolTip, shortcut.toString(QKeySequence::NativeText)));
    button->setCheckable(checkable);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    return button;
}

QStringList availablePortNames()
{
    QStringList names;
    const QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();
    names.reserve(ports.size());
    for (const QSerialPortInfo &port : ports)
        names.append(port.portName());
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    return names;
}

void prepareConfigurationDialog(QDialog &dialog)
{
    dialog.ensurePolished();
    auto *layout = dialog.layout();
    dialog.setMinimumWidth(qMax(kConfigurationDialogMinWidth, layout->totalMinimumSize().width()));
    // minimumSizeHint не учитывает всю высоту перенесённого текста.
    dialog.setMinimumHeight(qMax(layout->totalMinimumSize().height(), layout->totalHeightForWidth(dialog.minimumWidth())));
    dialog.adjustSize();
}

void warnAboutConfigurationChange(const FpgaPipelineConfig &configuration, QWidget *parent)
{
    const auto &previous = ProjectManager::instance()->fpgaConfiguration();
    if (previous.isValid() && previous != configuration) {
        QMessageBox::warning(parent, QStringLiteral("Изменена конфигурация ПЛИС"),
            QStringLiteral("Сцена не соответствует последней экспортированной конфигурации. "
                "Сохраните новый tube_config_pkg.sv и пересоберите прошивку ПЛИС."));
    }
}

// ConfigurationExportFields - поле пути конфигурации и кнопка выбора файла.
class ConfigurationExportFields : public QVBoxLayout
{
public:
    ConfigurationExportFields(const QString &path, QWidget *parent)
        : QVBoxLayout()
    {
        setObjectName("ConfigurationExportFields");
        auto *layout = this;
        layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(10);
        auto *caption = new QLabel(QStringLiteral("Файл конфигурации"), parent);
        caption->setObjectName("DialogFieldLabel");
        layout->addWidget(caption);
        auto *row = new QHBoxLayout;
        m_path = new QLineEdit(path, parent);
        m_path->setObjectName("FpgaConfigurationPathEdit");
        m_path->setMinimumWidth(0);
        m_path->setToolTip(QStringLiteral("Файл tube_config_pkg.sv для отдельной сборки проекта ПЛИС"));
        auto *browse = new QPushButton(QStringLiteral("Обзор"), parent);
        browse->setObjectName("ConfigurationBrowseButton");
        browse->setShortcut(QKeySequence("Alt+O"));
        browse->setToolTip(QStringLiteral("Обзор (Alt+O)"));
        connect(browse, &QPushButton::clicked, this, [this] {
            const auto file = QFileDialog::getSaveFileName(m_path->window(), QStringLiteral("Экспорт конфигурации ПЛИС"), m_path->text(),
                QStringLiteral("SystemVerilog (*.sv);;Все файлы (*.*)"));
            if (!file.isEmpty()) m_path->setText(file);
        });
        row->addWidget(m_path, 1); row->addWidget(browse);
        layout->addLayout(row);
    }
    QString filePath() const { return m_path->text().trimmed(); }
private:
    QLineEdit *m_path = nullptr;
};

// UartStreamingDialog - диалог порта, скоростей и интервала перед началом передачи.
class UartStreamingDialog : public QDialog
{
public:
    UartStreamingDialog(const QString &path, QWidget *parent)
        : QDialog(parent)
    {
        setObjectName(QStringLiteral("UartStreamingDialog"));
        setWindowTitle(QStringLiteral("Загрузка по UART"));
        setModal(true);
        setMinimumWidth(kConfigurationDialogMinWidth);

        auto *titleLabel = new QLabel(QStringLiteral("Загрузка по UART"), this);
        titleLabel->setObjectName(QStringLiteral("DialogTitleLabel"));

        const auto description = path.isEmpty()
            ? QStringLiteral("Передаются только параметры 3D-вида. Файл tube_config_pkg.sv не требуется.")
            : QStringLiteral("Сначала загружается сцена, затем передаются параметры 3D-вида. Интервал 0 — без дополнительной паузы.");
        auto *descriptionLabel = new QLabel(description, this);
        descriptionLabel->setObjectName(QStringLiteral("DialogDescriptionLabel"));
        descriptionLabel->setWordWrap(true);

        m_portCombo = new QComboBox(this);
        m_portCombo->setObjectName(QStringLiteral("UartPortCombo"));
        m_portCombo->setEditable(true);

        auto *refreshButton = new QPushButton(QStringLiteral("Обновить"), this);
        refreshButton->setObjectName(QStringLiteral("SecondaryButton"));
        refreshButton->setShortcut(QKeySequence("Alt+R"));
        refreshButton->setToolTip(QStringLiteral("Обновить список портов (Alt+R)"));
        connect(refreshButton, &QPushButton::clicked, this, [this]() {
            refreshPorts(m_portCombo->currentText());
        });

        auto *portRow = new QWidget(this);
        auto *portLayout = new QHBoxLayout(portRow);
        portLayout->setContentsMargins(0, 0, 0, 0);
        portLayout->setSpacing(8);
        portLayout->addWidget(m_portCombo, 1);
        portLayout->addWidget(refreshButton, 0);

        m_loadBaudRateSpin = new ExpressionSpinBox(this);
        m_loadBaudRateSpin->setObjectName(QStringLiteral("UartLoadBaudRateSpin"));
        m_loadBaudRateSpin->setRange(1200, 4000000);
        m_loadBaudRateSpin->setSingleStep(9600);

        m_baudRateSpin = new ExpressionSpinBox(this);
        m_baudRateSpin->setObjectName(QStringLiteral("UartBaudRateSpin"));
        m_baudRateSpin->setRange(1200, 4000000);
        m_baudRateSpin->setSingleStep(9600);

        m_intervalSpin = new ExpressionSpinBox(this);
        m_intervalSpin->setObjectName(QStringLiteral("UartIntervalSpin"));
        m_intervalSpin->setRange(kMinimumUartIntervalMs, kMaximumUartIntervalMs);
        m_intervalSpin->setSingleStep(1);
        m_intervalSpin->setSpecialValueText(QStringLiteral("Без дополнительной паузы"));
        m_intervalSpin->setSuffix(QStringLiteral(" мс"));

        m_modeCombo = new QComboBox(this);
        m_modeCombo->setObjectName("UartUploadModeCombo");
        m_modeCombo->addItems({QStringLiteral("Обычная загрузка"), QStringLiteral("Пошаговая отладка")});
        connect(m_modeCombo, &QComboBox::currentIndexChanged, this, [this, descriptionLabel, description](int index) {
            const bool debug = index == 1;
            m_intervalSpin->setEnabled(!debug);
            descriptionLabel->setText(debug
                ? QStringLiteral("Первый объект отправится сразу. Управление пошаговой отправкой откроется в отдельном окне. Фоновые обновления отключены.")
                : description);
            prepareConfigurationDialog(*this);
        });

        auto *form = new QGridLayout();
        form->setObjectName(QStringLiteral("UartStreamingForm"));
        form->setContentsMargins(0, 0, 0, 0);
        form->setHorizontalSpacing(14);
        form->setVerticalSpacing(10);
        addFormRow(form, 0, QStringLiteral("Порт"), portRow);
        addFormRow(form, 1, QStringLiteral("Загрузка, бод"), m_loadBaudRateSpin);
        addFormRow(form, 2, QStringLiteral("Управление, бод"), m_baudRateSpin);
        addFormRow(form, 3, QStringLiteral("Интервал"), m_intervalSpin);
        addFormRow(form, 4, QStringLiteral("Режим"), m_modeCombo);
        form->setColumnStretch(1, 1);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Запустить"));
        buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Отмена"));

        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(22, 20, 22, 18);
        layout->setSpacing(14);
        layout->addWidget(titleLabel);
        layout->addWidget(descriptionLabel);
        layout->addSpacing(2);
        layout->addLayout(form);
        if (!path.isEmpty()) {
            auto *separator = new QFrame(this);
            separator->setObjectName("FpgaStreamingSeparator");
            layout->addWidget(separator);
            auto *hint = new QLabel(QStringLiteral("Файл tube_config_pkg.sv будет сохранён автоматически перед открытием порта."), this);
            hint->setObjectName("ConfigurationAutoSaveNotice");
            hint->setWordWrap(true);
            layout->addWidget(hint);
            m_configuration = new ConfigurationExportFields(path, this);
            layout->addLayout(m_configuration);
        }
        layout->addWidget(buttons);
    }

    void loadSettings(const QSettings &settings)
    {
        const QString savedPort = settings.value(QStringLiteral("fpga/uartPort")).toString();
        refreshPorts(savedPort);
        m_loadBaudRateSpin->setValue(settings.value(QStringLiteral("fpga/uartLoadBaudRate"), 921600).toInt());
        // Старая общая скорость могла относиться к загрузке сцены, поэтому
        // не используем ее для нового отдельного параметра скорости управления.
        m_baudRateSpin->setValue(settings.value(QStringLiteral("fpga/uartControlBaudRate"), kDefaultUartBaudRate).toInt());
        m_intervalSpin->setValue(settings.value(QStringLiteral("fpga/uartIntervalMs"), kDefaultUartIntervalMs).toInt());
    }

    QString portName() const { return m_portCombo->currentText().trimmed(); }
    int loadBaudRate() const { return m_loadBaudRateSpin->value(); }
    int baudRate() const { return m_baudRateSpin->value(); }
    int intervalMs() const { return m_intervalSpin->value(); }
    bool debugMode() const { return m_modeCombo->currentIndex() == 1; }
    QString configurationPath() const { return m_configuration ? m_configuration->filePath() : QString(); }

private:
    void addFormRow(QGridLayout *form, int row, const QString &labelText, QWidget *field)
    {
        auto *label = new QLabel(labelText, this);
        label->setObjectName(QStringLiteral("DialogFieldLabel"));
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        label->setMinimumWidth(82);
        form->addWidget(label, row, 0, Qt::AlignRight | Qt::AlignVCenter);
        form->addWidget(field, row, 1);
    }

    void refreshPorts(const QString &preferredPort)
    {
        const QString current = preferredPort.trimmed().isEmpty() ? m_portCombo->currentText().trimmed() : preferredPort.trimmed();
        QStringList ports = availablePortNames();
        if (!current.isEmpty() && !ports.contains(current))
            ports.prepend(current);

        m_portCombo->clear();
        m_portCombo->addItems(ports);
        if (!current.isEmpty())
            m_portCombo->setCurrentText(current);
    }

    QComboBox *m_portCombo = nullptr;
    QComboBox *m_modeCombo = nullptr;
    QSpinBox *m_loadBaudRateSpin = nullptr;
    QSpinBox *m_baudRateSpin = nullptr;
    QSpinBox *m_intervalSpin = nullptr;
    ConfigurationExportFields *m_configuration = nullptr;
};
}

FpgaStreamingPanel::FpgaStreamingPanel(QWidget *parent)
    : BasePanel(parent)
{
    setPanelName(QStringLiteral("FpgaStreamingPanel"));

    m_binButton = createIconButton(QStringLiteral(":/icons/icons/fpga/bin.svg"), QStringLiteral("BIN dump"), this, true, QKeySequence("Ctrl+Alt+B"));
    m_simulatorButton = createIconButton(QStringLiteral(":/icons/icons/fpga/simulator.svg"), QStringLiteral("Симулятор ПЛИС"), this, true, QKeySequence("Ctrl+Alt+F"));
    m_uartButton = createIconButton(QStringLiteral(":/icons/icons/fpga/uart.svg"), QStringLiteral("UART"), this, true, QKeySequence("Ctrl+Alt+U"));
    m_startButton = createIconButton(QStringLiteral(":/icons/icons/fpga/play.svg"), QStringLiteral("Запустить выбранные режимы"), this, false, QKeySequence("Ctrl+Return"));
    m_stopButton = createIconButton(QStringLiteral(":/icons/icons/fpga/stop.svg"), QStringLiteral("Остановить активные режимы"), this, false, QKeySequence("Ctrl+Shift+Return"));
    m_stopButton->setEnabled(false);
    m_simulatorButton->setChecked(true);
    m_exportConfigurationButton = createIconButton(QStringLiteral(":/icons/icons/fpga/configuration.svg"),
        QStringLiteral("Экспорт конфигурации ПЛИС"), this, false, QKeySequence("Ctrl+Alt+E"));
    m_exportConfigurationButton->setObjectName("ExportFpgaConfigurationButton");

    m_uartTransport = new FpgaUartTransport(this);
    connect(m_uartTransport, &FpgaUartTransport::setupComplete, this, [this]() {
        emit ProjectManager::instance()->logMessage(QStringLiteral("UART: сцена загружена; управление %1 бод, интервал %2 мс.")
            .arg(m_uartConfig.baudRate).arg(m_uartConfig.intervalMs));
    });
    connect(m_uartTransport, &FpgaUartTransport::positionRequested, this, &FpgaStreamingPanel::transmitUartFrame);
    connect(m_uartTransport, &FpgaUartTransport::debugObjectStarted, this, [this](int number, int total, int object) {
        updateDebugProgress(number, total, object, false);
    });
    connect(m_uartTransport, &FpgaUartTransport::debugObjectSent, this, [this](int number, int total, int object) {
        updateDebugProgress(number, total, object, true);
    });
    connect(m_uartTransport, &QThread::finished, this, [this] {
        if (!m_uartStreaming || !m_uartConfig.debugMode || m_uartTransport->isRunning()) return;
        m_uartStreaming = false; m_uartScene = {};
        if (m_debugNextButton) m_debugNextButton->setEnabled(false);
        if (m_debugStopButton) m_debugStopButton->setText(QStringLiteral("Закрыть"));
        setRunning(simulatorModeActive());
    });
    connect(m_uartTransport, &FpgaUartTransport::failed, this, [this](const QString &error) {
        stopUartStreaming();
        setRunning(simulatorModeActive());
        QMessageBox::warning(m_debugDialog && m_debugDialog->isVisible() ? static_cast<QWidget *>(m_debugDialog) : this,
                             QStringLiteral("UART"), error);
    });

    auto *flow = createFlowPanel(this);
    for (auto *button : {m_binButton, m_simulatorButton, m_uartButton, m_exportConfigurationButton, m_startButton, m_stopButton})
        flow->addWidget(button);
    connect(m_exportConfigurationButton, &QToolButton::clicked, this, &FpgaStreamingPanel::exportConfiguration);

    connect(m_startButton, &QToolButton::clicked, this, &FpgaStreamingPanel::startStreaming);
    connect(m_stopButton, &QToolButton::clicked, this, &FpgaStreamingPanel::stopStreaming);
    connect(m_binButton, &QToolButton::toggled, this, &FpgaStreamingPanel::modeSelectionChanged);
    connect(m_simulatorButton, &QToolButton::toggled, this, &FpgaStreamingPanel::modeSelectionChanged);
    connect(m_uartButton, &QToolButton::toggled, this, &FpgaStreamingPanel::modeSelectionChanged);
    connect(ProjectManager::instance(), &ProjectManager::projectChanged, this, &FpgaStreamingPanel::invalidatePackets);
    connect(ProjectManager::instance(), &ProjectManager::projectLoaded, this, &FpgaStreamingPanel::invalidatePackets);
}

FpgaStreamingPanel::~FpgaStreamingPanel() { stopUartStreaming(); }

void FpgaStreamingPanel::createDebugDialog()
{
    if (m_debugDialog) return;
    m_debugDialog = new QDialog(this);
    m_debugDialog->setObjectName("UartDebugDialog");
    m_debugDialog->setWindowTitle(QStringLiteral("Пошаговая загрузка по UART"));
    m_debugDialog->setModal(false);
    auto *box = new QVBoxLayout(m_debugDialog);
    box->setContentsMargins(22, 20, 22, 18); box->setSpacing(14);
    auto *title = new QLabel(QStringLiteral("Пошаговая отладка"), m_debugDialog);
    title->setObjectName("DialogTitleLabel");
    m_debugStatus = new QLabel(m_debugDialog); m_debugStatus->setObjectName("UartDebugStatus");
    m_debugStatus->setWordWrap(true);
    m_debugDetails = new QLabel(m_debugDialog); m_debugDetails->setObjectName("UartDebugDetails");
    m_debugDetails->setWordWrap(true); m_debugDetails->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_debugDetails->setMinimumHeight(m_debugDetails->fontMetrics().lineSpacing() * 2);
    m_debugNextButton = new QPushButton(QStringLiteral("Следующий объект"), m_debugDialog);
    m_debugNextButton->setObjectName("UartDebugNextButton");
    m_debugNextButton->setToolTip(QStringLiteral("Отправить все параметры и маски следующего аппаратного объекта"));
    m_debugNextButton->setDefault(true);
    m_debugStopButton = new QPushButton(QStringLiteral("Остановить"), m_debugDialog);
    m_debugStopButton->setObjectName("UartDebugStopButton");
    m_debugStopButton->setAutoDefault(false);
    connect(m_debugNextButton, &QPushButton::clicked, this, [this] {
        if (m_uartTransport->advanceDebugObject()) {
            m_debugNextButton->setEnabled(false);
            m_debugStatus->setText(QStringLiteral("Отправка следующего объекта…"));
        }
    });
    connect(m_debugStopButton, &QPushButton::clicked, this, [this] {
        if (m_uartStreaming && m_uartConfig.debugMode) {
            stopUartStreaming();
            setRunning(simulatorModeActive());
        } else m_debugDialog->close();
    });
    connect(m_debugDialog, &QDialog::finished, this, [this] {
        if (m_uartStreaming && m_uartConfig.debugMode) {
            stopUartStreaming();
            setRunning(simulatorModeActive());
        }
    });
    box->addWidget(title); box->addWidget(m_debugStatus); box->addWidget(m_debugDetails);
    auto *buttons = new QHBoxLayout;
    buttons->addStretch(); buttons->addWidget(m_debugStopButton); buttons->addWidget(m_debugNextButton);
    box->addLayout(buttons);
}

void FpgaStreamingPanel::updateDebugProgress(int number, int total, int objectIndex, bool sent)
{
    if (!m_uartStreaming || !m_uartConfig.debugMode || !m_debugStatus) return;
    const bool complete = sent && number == total;
    m_debugStatus->setText(complete ? QStringLiteral("Отправка завершена · %1 объектов").arg(total)
        : (sent ? QStringLiteral("Отправлен объект %1 из %2") : QStringLiteral("Отправка объекта %1 из %2…")).arg(number).arg(total));
    m_debugNextButton->setEnabled(sent && !complete);
    if (objectIndex >= 0 && objectIndex < m_uartScene.objects.size()) {
        const auto &object = m_uartScene.objects[objectIndex];
        QString title = object.type;
        for (const auto &entry : FpgaSchemaRegistry::instance()->editorObjectCatalog())
            if (entry.typeName == object.type) title = entry.title;
        if (object.type == "staticgroup") title = QStringLiteral("Статическое изображение");
        else if (object.type == "symbols") title = QStringLiteral("Текст");
        else if (object.type == "rectangle_a") title = QStringLiteral("Прямоугольник");
        else if (object.type == "RibonScale") title = QStringLiteral("Шкала скорости");
        QString details = object.type == "layer3d" ? QStringLiteral("3D-вид · слово управления, 19 байт")
            : QStringLiteral("%1 · Параметры %2–%3").arg(title).arg(object.startParamIndex)
                .arg(object.startParamIndex + object.iparams.size() - 1);
        if (object.memId >= 0) details += QStringLiteral(" · RAM %1").arg(object.memId);
        m_debugDetails->setText(details);
    }
    if (sent) emit ProjectManager::instance()->logMessage(
        QStringLiteral("UART отладка: отправлен объект %1/%2. %3").arg(number).arg(total).arg(m_debugDetails->text()));
}

bool FpgaStreamingPanel::compilePackets()
{
    QString error;
    m_bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error);
    m_hasBundle = error.isEmpty() && m_bundle.document.isValid();
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Пакеты ПЛИС"), error);
    }
    return m_hasBundle;
}

void FpgaStreamingPanel::startStreaming()
{
    if (m_running) return;
    if (!hasSelectedMode()) {
        QMessageBox::information(this, QStringLiteral("ПЛИС"), QStringLiteral("Выберите хотя бы один режим загрузки."));
        return;
    }

    if (!ensureCompiled())
        return;
    const quint64 sceneRevision = ProjectManager::instance()->sceneRevision();

    if (m_uartButton->isChecked()) {
        if (!configureUartStreaming())
            return;
        if (ProjectManager::instance()->sceneRevision() != sceneRevision) {
            QMessageBox::warning(this, QStringLiteral("Сцена изменена"),
                QStringLiteral("Сцена изменилась во время подготовки конфигурации. Повторите запуск UART для актуальной сцены."));
            return;
        }
    }

    if (m_binButton->isChecked()) {
        const QString fileName = QFileDialog::getSaveFileName(
            this,
            QStringLiteral("Сохранить BIN dump"),
            QStringLiteral("fpga_packets.bin"),
            QStringLiteral("BIN (*.bin);;Все файлы (*.*)")
        );
        if (!fileName.isEmpty()) {
            QString error;
            if (!FpgaPacketDump::writeBinary(fileName, m_bundle, &error)) {
                QMessageBox::warning(this, QStringLiteral("BIN dump"), error);
            } else {
                QMessageBox::information(
                    this,
                    QStringLiteral("BIN dump"),
                    QStringLiteral("BIN сохранен: %1 пакетов, %2 байт")
                        .arg(m_bundle.packets.size())
                        .arg(m_bundle.totalBytes())
                );
            }
        }
    }

    if (m_simulatorButton->isChecked()) {
        emit simulatorLaunchRequested();
        emit simulatorBundleReady(m_bundle);
    }

    if (m_uartButton->isChecked()) {
        startUartStreaming();
    }

    setRunning(m_simulatorButton->isChecked() || m_uartStreaming);
}

void FpgaStreamingPanel::stopStreaming()
{
    stopUartStreaming();
    setRunning(false);
}

void FpgaStreamingPanel::toggleUartMode()
{
    m_uartButton->setChecked(!m_uartButton->isChecked());
}

void FpgaStreamingPanel::toggleBinMode()
{
    m_binButton->setChecked(!m_binButton->isChecked());
}

void FpgaStreamingPanel::toggleSimulatorMode()
{
    m_simulatorButton->setChecked(!m_simulatorButton->isChecked());
}

void FpgaStreamingPanel::modeSelectionChanged()
{
    if (m_running)
        emit simulationActiveChanged(simulatorModeActive());
}

bool FpgaStreamingPanel::ensureCompiled()
{
    if (!m_hasBundle)
        return compilePackets();
    return m_hasBundle;
}

bool FpgaStreamingPanel::hasSelectedMode() const
{
    return m_binButton->isChecked() || m_simulatorButton->isChecked() || m_uartButton->isChecked();
}

bool FpgaStreamingPanel::simulatorModeActive() const
{
    return m_running && m_simulatorButton->isChecked();
}

bool FpgaStreamingPanel::configureUartStreaming()
{
    auto settings = ApplicationSettings::create();
    QString error;
    const bool only3d = !m_bundle.document.objects.isEmpty() && !m_bundle.document.hasPipelineStages();
    FpgaPipelineConfig configuration;
    if (!only3d) {
        configuration = FpgaPipelineConfig::fromScene(m_bundle.document, &error);
        if (!configuration.isValid()) {
            QMessageBox::warning(this, QStringLiteral("Конфигурация ПЛИС"), error);
            return false;
        }
        warnAboutConfigurationChange(configuration, this);
    }
    UartStreamingDialog dialog(only3d ? QString() : defaultConfigurationPath(), this);
    dialog.loadSettings(settings);
    prepareConfigurationDialog(dialog);
    if (dialog.exec() != QDialog::Accepted)
        return false;

    if (dialog.portName().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("UART"), QStringLiteral("Выберите или введите UART порт."));
        return false;
    }
    // Порт не открывается до успешного сохранения файла для того же bundle.
    if (!only3d && !saveConfiguration(dialog.configurationPath())) return false;
    m_uartConfiguration = configuration;

    m_uartConfig.portName = dialog.portName();
    m_uartConfig.baudRate = dialog.baudRate();
    m_uartConfig.loadBaudRate = dialog.loadBaudRate();
    m_uartConfig.intervalMs = dialog.intervalMs();
    m_uartConfig.writeInitialZero = true;
    m_uartConfig.writeTimeoutMs = 5000;
    m_uartConfig.debugMode = dialog.debugMode();

    settings.setValue(QStringLiteral("fpga/uartPort"), m_uartConfig.portName);
    settings.setValue(QStringLiteral("fpga/uartLoadBaudRate"), m_uartConfig.loadBaudRate);
    settings.setValue(QStringLiteral("fpga/uartControlBaudRate"), m_uartConfig.baudRate);
    settings.setValue(QStringLiteral("fpga/uartIntervalMs"), m_uartConfig.intervalMs);
    return true;
}

void FpgaStreamingPanel::startUartStreaming()
{
    if (m_uartConfig.debugMode) {
        createDebugDialog();
        m_debugStatus->setText(QStringLiteral("Подключение к UART…"));
        m_debugDetails->clear(); m_debugNextButton->setEnabled(false);
        m_debugStopButton->setText(QStringLiteral("Остановить"));
        m_debugDetails->ensurePolished();
        m_debugDetails->setMinimumHeight(m_debugDetails->fontMetrics().lineSpacing() * 2);
        prepareConfigurationDialog(*m_debugDialog);
        m_debugDialog->show(); m_debugDialog->raise(); m_debugDialog->activateWindow();
    } else if (m_debugDialog) m_debugDialog->hide();
    m_lastSceneRevision = ProjectManager::instance()->sceneRevision();
    QString error;
    m_uartStreaming = m_uartTransport->startStreaming(m_bundle, m_uartConfig, &error);
    if (m_uartStreaming) {
        m_uartScene = m_bundle.document;
        m_lastLayer3dInit.clear();
        if (!m_uartConfig.debugMode) {
            for (const auto &object : m_uartScene.objects)
                if (object.type == "layer3d") m_lastLayer3dInit = object.iparams.first();
        }
    } else QMessageBox::warning(this, QStringLiteral("UART"), error);
}

void FpgaStreamingPanel::stopUartStreaming()
{
    if (m_uartStreaming && m_uartConfig.debugMode && m_debugStatus) {
        m_debugStatus->setText(QStringLiteral("Отладка остановлена"));
        m_debugNextButton->setEnabled(false);
        m_debugStopButton->setText(QStringLiteral("Закрыть"));
    }
    m_uartStreaming = false;
    m_uartScene = {};
    m_lastLayer3dInit.clear();
    if (m_uartTransport) m_uartTransport->stopStreaming();
}

void FpgaStreamingPanel::finishLayer3dIfRemoved()
{
    if (m_lastLayer3dInit.isEmpty()) return;
    const auto *view = ProjectManager::instance()->threeDViewObject();
    if (view && view->isExportEnabled()) return;
    BitParser::inject(m_lastLayer3dInit, Layer3dFormat::enableOffset, 1, 0);
    m_uartTransport->finishLayer3d(FpgaPacketCompiler::layer3dPacket(m_lastLayer3dInit).bytes);
    m_lastLayer3dInit.clear();
}

void FpgaStreamingPanel::transmitUartFrame()
{
    m_updateScheduled = false;
    if (!m_uartStreaming || m_uartConfig.debugMode) return;
    auto *project = ProjectManager::instance();
    if (project->sceneRevision() != m_lastSceneRevision) {
        QString error;
        auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error, &m_uartScene);
        if (!bundle.document.isValid()) {
            stopUartStreaming();
            setRunning(simulatorModeActive());
            QMessageBox::warning(this, QStringLiteral("UART"), QStringLiteral("Передача UART остановлена.\n\n") + error);
            return;
        }
        // Удаление последнего 3D-вида оставляет сеанс без этапов до повторного добавления.
        const bool compatible = bundle.document.hasPipelineStages()
            ? m_uartConfiguration.isValid() && FpgaPipelineConfig::fromScene(bundle.document, &error) == m_uartConfiguration
            : m_uartConfiguration.stages.isEmpty();
        if (!compatible) {
            stopUartStreaming();
            setRunning(simulatorModeActive());
            QMessageBox::warning(this, QStringLiteral("Изменена конфигурация ПЛИС"),
                QStringLiteral("Передача UART остановлена: изменена структура аппаратного конвейера. "
                    "Экспортируйте новый tube_config_pkg.sv и пересоберите прошивку ПЛИС.\n\n") + error);
            return;
        }
        m_uartTransport->updateScene(bundle);
        m_lastSceneRevision = project->sceneRevision();
    }
    auto *view = project->threeDViewObject();
    if (view && view->isExportEnabled()) {
        m_lastLayer3dInit = view->serializeInit();
        m_uartTransport->updatePosition(FpgaPacketCompiler::layer3dPacket(m_lastLayer3dInit).bytes);
    }
}

void FpgaStreamingPanel::setRunning(bool running)
{
    m_running = running;
    m_startButton->setEnabled(!m_running);
    m_stopButton->setEnabled(m_running);
    emit simulationActiveChanged(simulatorModeActive());
}

void FpgaStreamingPanel::invalidatePackets()
{
    m_hasBundle = false;
    if (!m_uartStreaming || m_uartConfig.debugMode) return;
    finishLayer3dIfRemoved();
    // Движение самолёта не меняет ревизию сцены, но должно заменить ожидающий кадр.
    if (!m_updateScheduled) {
        m_updateScheduled = true;
        QTimer::singleShot(0, this, &FpgaStreamingPanel::transmitUartFrame);
    }
}

QString FpgaStreamingPanel::defaultConfigurationPath() const
{
    const auto project = ProjectManager::instance()->getFilePath();
    const QString directory = project.isEmpty()
        ? ApplicationSettings::create().value("fpga/configurationDirectory", QDir::homePath()).toString()
        : QFileInfo(project).absolutePath();
    return QDir(directory).filePath(QStringLiteral("tube_config_pkg.sv"));
}

bool FpgaStreamingPanel::saveConfiguration(const QString &path)
{
    QString error;
    if (path.isEmpty() || !ProjectManager::instance()->exportFpgaConfiguration(path, m_bundle.document, &error)) {
        QMessageBox::warning(this, QStringLiteral("Экспорт конфигурации ПЛИС"),
            path.isEmpty() ? QStringLiteral("Укажите путь к файлу tube_config_pkg.sv.") : error);
        return false;
    }
    auto settings = ApplicationSettings::create();
    settings.setValue("fpga/configurationDirectory", QFileInfo(path).absolutePath());
    return true;
}

void FpgaStreamingPanel::exportConfiguration()
{
    if (!ensureCompiled()) return;
    QString error;
    const auto configuration = FpgaPipelineConfig::fromScene(m_bundle.document, &error);
    if (!configuration.isValid()) { QMessageBox::warning(this, QStringLiteral("Конфигурация ПЛИС"), error); return; }
    warnAboutConfigurationChange(configuration, this);
    QDialog dialog(this);
    dialog.setObjectName("FpgaConfigurationDialog");
    dialog.setWindowTitle(QStringLiteral("Экспорт конфигурации ПЛИС"));
    dialog.setMinimumWidth(kConfigurationDialogMinWidth);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 20, 22, 18); layout->setSpacing(14);
    auto *title = new QLabel(QStringLiteral("Экспорт конфигурации ПЛИС"), &dialog);
    title->setObjectName("DialogTitleLabel"); layout->addWidget(title);
    auto *fields = new ConfigurationExportFields(defaultConfigurationPath(), &dialog);
    layout->addLayout(fields);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);

    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    prepareConfigurationDialog(dialog);
    if (dialog.exec() == QDialog::Accepted) saveConfiguration(fields->filePath());
}
