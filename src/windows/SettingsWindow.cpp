// SettingsWindow - окно настроек приложения.

#include "SettingsWindow.h"
#include "AppearanceManager.h"
#include "ProjectManager.h"
#include "FpgaSchemaRegistry.h"
#include "ExpressionSpinBox.h"
#include "EditorGestures.h"

#include <QKeySequence>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QIcon>
#include <QPushButton>
#include <QLabel>
#include "ApplicationSettings.h"
#include <QListWidget>
#include <QScrollArea>
#include <QStackedWidget>
#include <QSpinBox>
#include <QColorDialog>
#include <QShowEvent>
#include <QScrollBar>

SettingsWindow::SettingsWindow(QWidget *parent) : QDialog(parent)
{
    setWindowTitle("Настройки");
    setObjectName("SettingsWindow");
    setModal(true);
    setMinimumSize(720, 480);
    resize(960, 600);

    createWidgets();
    loadSettings();
    connect(AppearanceManager::instance(), &AppearanceManager::styleChanged, this, [this]() {
        updateColorButtonIcon(m_gridColorButton, m_currentGridColor);
        updateColorButtonIcon(m_snapCanvasColorButton, m_currentSnapCanvasColor);
        updateColorButtonIcon(m_snapGridColorButton, m_currentSnapGridColor);
        updateColorButtonIcon(m_snapObjectColorButton, m_currentSnapObjectColor);
        alignSettingsFields();
    });
}

void SettingsWindow::createWidgets()
{
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(24, 22, 24, 20);
    mainLayout->setSpacing(18);
    auto *contentLayout = new QHBoxLayout();
    contentLayout->setSpacing(18);

    m_listWidget = new QListWidget(this);
    m_listWidget->setObjectName("SettingsNavigationList");
    m_listWidget->addItem("Настройки");
    m_listWidget->addItem("Горячие клавиши");

    m_stackedWidget = new QStackedWidget(this);

    // Вкладка "Настройки"
    auto *settingsWidget = new QWidget(this);
    auto *settingsLayout = new QVBoxLayout(settingsWidget);
    settingsLayout->setContentsMargins(0, 0, 0, 0);
    settingsLayout->setSpacing(18);

    auto settingsForm = [this](QGroupBox *group) {
        auto *form = new QFormLayout(group);
        form->setContentsMargins(18, 20, 18, 18);
        form->setHorizontalSpacing(18);
        form->setVerticalSpacing(14);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        m_settingsForms.append(form);
        return form;
    };

    auto *generalGroup = new QGroupBox(QStringLiteral("Общие"), this);
    auto *generalLayout = settingsForm(generalGroup);

    m_autoLoadCheck = new QCheckBox("Загружать последний проект", this);
    generalLayout->addRow(m_autoLoadCheck);
    m_fastMoveStepSpin = new ExpressionSpinBox(this);
    m_fastMoveStepSpin->setObjectName("FastMoveStepSpin");
    m_fastMoveStepSpin->setRange(1, 10000);
    m_fastMoveStepSpin->setSuffix(QStringLiteral(" пикселей"));
    generalLayout->addRow(QStringLiteral("Шаг Shift + стрелки:"), m_fastMoveStepSpin);
    settingsLayout->addWidget(generalGroup);

    auto *pipelineGroup = new QGroupBox(QStringLiteral("ПЛИС — конвейер"), this);
    auto *pipelineLayout = settingsForm(pipelineGroup);
    m_fpgaParameterArraySizeSpin = new ExpressionSpinBox(this);
    m_fpgaParameterArraySizeSpin->setObjectName("FpgaParameterArraySizeSpin");
    m_fpgaParameterArraySizeSpin->setRange(1, ApplicationSettings::maximumFpgaParameterArraySize);
    m_fpgaParameterArraySizeSpin->setToolTip(QStringLiteral(
        "Общий лимит слов параметров конвейера. По умолчанию — 200. "
        "При изменении значения экспортируйте конфигурацию и пересоберите прошивку ПЛИС."));
    pipelineLayout->addRow(QStringLiteral("Количество слов параметров:"), m_fpgaParameterArraySizeSpin);
    settingsLayout->addWidget(pipelineGroup);

    auto *fpgaGroup = new QGroupBox(QStringLiteral("ПЛИС — статические изображения"), this);
    auto *fpgaLayout = settingsForm(fpgaGroup);
    m_staticGroupPixelsSpin = new ExpressionSpinBox(this);
    m_staticGroupPixelsSpin->setObjectName("StaticGroupPixelsSpin");
    m_staticGroupPixelsSpin->setRange(1, 65536);
    m_staticGroupPixelsSpin->setSuffix(QStringLiteral(" пикселей"));
    fpgaLayout->addRow(QStringLiteral("Ёмкость памяти:"), m_staticGroupPixelsSpin);
    m_staticGroupElementsSpin = new ExpressionSpinBox(this);
    m_staticGroupElementsSpin->setObjectName("StaticGroupElementsSpin");
    m_staticGroupElementsSpin->setRange(1, 65536);
    fpgaLayout->addRow(QStringLiteral("Количество элементов:"), m_staticGroupElementsSpin);
    settingsLayout->addWidget(fpgaGroup);

    auto *symbolsGroup = new QGroupBox(QStringLiteral("ПЛИС — SYMBOLs"), this);
    auto *symbolsLayout = settingsForm(symbolsGroup);
    m_symbolPixelsSpin = new ExpressionSpinBox(this);
    m_symbolPixelsSpin->setObjectName("SymbolPixelsSpin");
    m_symbolPixelsSpin->setRange(1, 65536);
    m_symbolPixelsSpin->setSuffix(QStringLiteral(" точек"));
    m_symbolPixelsSpin->setToolTip(QStringLiteral(
        "Ёмкость одного банка масок шрифта. Одна точка — 3 бита в ПЛИС и 1 байт при передаче. "
        "Максимум 65536 точек при 16-битной адресации."));
    symbolsLayout->addRow(QStringLiteral("Ёмкость памяти символов:"), m_symbolPixelsSpin);
    settingsLayout->addWidget(symbolsGroup);

    auto *snapGroup = new QGroupBox(QStringLiteral("Сетка и привязки"), this);
    auto *formLayout = settingsForm(snapGroup);

    m_gridStepSpin = new ExpressionSpinBox(this);
    m_gridStepSpin->setObjectName(QStringLiteral("GridStepSpin"));
    m_gridStepSpin->setRange(1, 1000);
    formLayout->addRow("Шаг сетки:", m_gridStepSpin);

    m_gridColorButton = new QPushButton(this);
    m_gridColorButton->setObjectName("ColorSwatchButton");
    m_gridColorButton->setToolTip(tr("Цвет сетки (Alt+G)"));
    m_gridColorButton->setShortcut(QKeySequence("Alt+G"));
    connect(m_gridColorButton, &QPushButton::clicked, this, [this]() {
        chooseColor(&m_currentGridColor, m_gridColorButton, QStringLiteral("Цвет сетки"));
    });
    formLayout->addRow("Цвет сетки:", m_gridColorButton);

    m_snapCanvasColorButton = new QPushButton(this);
    m_snapCanvasColorButton->setObjectName("ColorSwatchButton");
    m_snapCanvasColorButton->setToolTip(tr("Цвет линий границ (Alt+C)"));
    m_snapCanvasColorButton->setShortcut(QKeySequence("Alt+C"));
    connect(m_snapCanvasColorButton, &QPushButton::clicked, this, [this]() {
        chooseColor(&m_currentSnapCanvasColor, m_snapCanvasColorButton, QStringLiteral("Цвет привязки к границам"));
    });
    formLayout->addRow("Линии границ:", m_snapCanvasColorButton);

    m_snapGridColorButton = new QPushButton(this);
    m_snapGridColorButton->setObjectName("ColorSwatchButton");
    m_snapGridColorButton->setToolTip(tr("Цвет линий сетки (Alt+S)"));
    m_snapGridColorButton->setShortcut(QKeySequence("Alt+S"));
    connect(m_snapGridColorButton, &QPushButton::clicked, this, [this]() {
        chooseColor(&m_currentSnapGridColor, m_snapGridColorButton, QStringLiteral("Цвет привязки к сетке"));
    });
    formLayout->addRow("Линии сетки:", m_snapGridColorButton);

    m_snapObjectColorButton = new QPushButton(this);
    m_snapObjectColorButton->setObjectName("ColorSwatchButton");
    m_snapObjectColorButton->setToolTip(tr("Цвет линий объектов (Alt+O)"));
    m_snapObjectColorButton->setShortcut(QKeySequence("Alt+O"));
    connect(m_snapObjectColorButton, &QPushButton::clicked, this, [this]() {
        chooseColor(&m_currentSnapObjectColor, m_snapObjectColorButton, QStringLiteral("Цвет привязки к объектам"));
    });
    formLayout->addRow("Линии объектов:", m_snapObjectColorButton);

    settingsLayout->addWidget(snapGroup);
    settingsLayout->addStretch();
    alignSettingsFields();
    auto *settingsScroll = new QScrollArea(this);
    settingsScroll->setWidgetResizable(true);

    settingsScroll->setWidget(settingsWidget);
    m_stackedWidget->addWidget(settingsScroll);

    // Вкладка "Горячие клавиши"
    auto *hotkeysScroll = new QScrollArea(this);
    hotkeysScroll->setObjectName("HotkeysScrollArea");
    hotkeysScroll->setWidgetResizable(true);


    auto *hotkeysWidget = new QWidget(hotkeysScroll);
    auto *hotkeysLayout = new QFormLayout(hotkeysWidget);
    hotkeysLayout->setContentsMargins(0, 0, 0, 0);
    hotkeysLayout->setHorizontalSpacing(22);
    hotkeysLayout->setVerticalSpacing(12);
    hotkeysLayout->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    hotkeysLayout->setRowWrapPolicy(QFormLayout::DontWrapRows);
    hotkeysLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    hotkeysLayout->addRow(new QLabel("<b>Файл:</b>", this));
    hotkeysLayout->addRow("Создать проект:", new QLabel(QKeySequence(QKeySequence::New).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Открыть проект:", new QLabel(QKeySequence(QKeySequence::Open).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Сохранить проект:", new QLabel(QKeySequence(QKeySequence::Save).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Сохранить как:", new QLabel(QKeySequence(QKeySequence::SaveAs).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Выход:", new QLabel(QKeySequence(QKeySequence::Quit).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Настройки приложения:", new QLabel(QKeySequence("Ctrl+,").toString(QKeySequence::NativeText), this));

    hotkeysLayout->addRow(new QLabel("<br><b>Редактирование:</b>", this));
    hotkeysLayout->addRow("Отменить:", new QLabel(QKeySequence(QKeySequence::Undo).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Повторить:", new QLabel(QKeySequence(QKeySequence::Redo).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Копировать:", new QLabel(QKeySequence(QKeySequence::Copy).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Вставить:", new QLabel(QKeySequence(QKeySequence::Paste).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Сдвинуть выделение на 1 пиксель:", new QLabel("← / ↑ / → / ↓", this));
    hotkeysLayout->addRow("Сдвинуть с настраиваемым шагом:", new QLabel("Shift + ← / ↑ / → / ↓", this));
    hotkeysLayout->addRow("Двигать по одной оси:", new QLabel("Shift после начала перетаскивания", this));
    hotkeysLayout->addRow("Переместить копию выделения:", new QLabel("Alt/Option + перетаскивание (зажать до начала)", this));
    hotkeysLayout->addRow("Отменить перетаскивание копии:", new QLabel("Esc", this));
    hotkeysLayout->addRow("Временно отключить привязки:", new QLabel("Alt/Option после начала движения", this));
    hotkeysLayout->addRow("Удалить объект:", new QLabel(QKeySequence(QKeySequence::Delete).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Удалить объект (Backspace):", new QLabel(QKeySequence(Qt::Key_Backspace).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Сгруппировать:", new QLabel(QKeySequence("Ctrl+G").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Разгруппировать:", new QLabel(QKeySequence("Ctrl+Shift+G").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Объединить в статическое изображение:", new QLabel(QKeySequence("Ctrl+Alt+G").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Изменить прозрачность:", new QLabel(QKeySequence("Ctrl+Alt+T").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Сохранять пропорции (вкл/выкл):", new QLabel(QKeySequence("Ctrl+Shift+P").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Поворот с шагом 15° (вкл/выкл):", new QLabel(QKeySequence("Ctrl+Shift+R").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Пропорции при перетаскивании ручки:", new QLabel("Shift + мышь", this));
    hotkeysLayout->addRow("Поворот с шагом 15° / 90°:", new QLabel("Shift / Ctrl + мышь", this));
    hotkeysLayout->addRow("Центр вращения внутри выделения:", new QLabel(EditorGestures::rotationPivotShortcut(), this));
    hotkeysLayout->addRow("На передний план:", new QLabel(QKeySequence("Ctrl+]").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("На задний план:", new QLabel(QKeySequence("Ctrl+[").toString(QKeySequence::NativeText), this));

    hotkeysLayout->addRow(new QLabel("<br><b>Выравнивание:</b>", this));
    hotkeysLayout->addRow("По левому краю:", new QLabel(QKeySequence("Ctrl+Alt+Left").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("По центру горизонтально:", new QLabel(QKeySequence("Ctrl+Alt+H").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("По правому краю:", new QLabel(QKeySequence("Ctrl+Alt+Right").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("По верхнему краю:", new QLabel(QKeySequence("Ctrl+Alt+Up").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("По центру вертикально:", new QLabel(QKeySequence("Ctrl+Alt+V").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("По нижнему краю:", new QLabel(QKeySequence("Ctrl+Alt+Down").toString(QKeySequence::NativeText), this));

    hotkeysLayout->addRow(new QLabel("<br><b>Вид и привязки:</b>", this));
    hotkeysLayout->addRow("Масштабирование относительно холста:", new QLabel("Ctrl + колесо мыши", this));
    hotkeysLayout->addRow("Панорамирование:", new QLabel("Зажать среднюю или правую кнопку мыши", this));
    hotkeysLayout->addRow("Добавить к выделению:", new QLabel("Shift + ЛКМ / Shift + рамка", this));
    hotkeysLayout->addRow("Переключить выделение объекта:", new QLabel("Ctrl + ЛКМ", this));
    hotkeysLayout->addRow("Перебрать объекты под курсором:", new QLabel("Повторные щелчки ЛКМ в одной точке", this));
    hotkeysLayout->addRow("Выбрать объект из списка под курсором:", new QLabel("Удерживать ЛКМ без движения", this));
    hotkeysLayout->addRow("Переместить ось симметрии:", new QLabel("ЛКМ + перетаскивание оси", this));
    hotkeysLayout->addRow("Отменить перетаскивание оси симметрии:", new QLabel(QKeySequence("Esc").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Сбросить масштаб:", new QLabel(QKeySequence("Ctrl+0").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Показать сетку:", new QLabel(QKeySequence("Shift+V").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Привязка к сетке:", new QLabel(QKeySequence("Shift+G").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Привязка к экрану:", new QLabel(QKeySequence("Shift+C").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Привязка к объектам:", new QLabel(QKeySequence("Shift+O").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Цвет фона:", new QLabel(QKeySequence("Ctrl+Alt+C").toString(QKeySequence::NativeText), this));
    const QStringList panelNames = {"Слои", "Список объектов", "Свойства объекта", "Библиотека объектов",
        "Настройки рабочей области", "Управление ПЛИС", "Симулятор ПЛИС", "Позиционирование самолета", "Редактирование статических изображений"};
    for (int i = 0; i < panelNames.size(); ++i)
        hotkeysLayout->addRow(QStringLiteral("Показать / скрыть: %1").arg(panelNames[i]), new QLabel(QKeySequence(QStringLiteral("Ctrl+Alt+%1").arg(i + 1)).toString(QKeySequence::NativeText), this));

    hotkeysLayout->addRow(new QLabel("<br><b>Редактор статических изображений:</b>", this));
    hotkeysLayout->addRow("Разрез на месте:", new QLabel("Удерживать H / V + ЛКМ", this));
    hotkeysLayout->addRow("Разрез через всё изображение:", new QLabel("Ctrl/⌘ + перетаскивание с линейки", this));
    hotkeysLayout->addRow("Симметричная пара разрезов:", new QLabel("Alt/Option + перетаскивание с линейки", this));
    hotkeysLayout->addRow("Симметричная пара насквозь:", new QLabel("Ctrl/⌘ + Alt/Option + перетаскивание", this));
    hotkeysLayout->addRow("Удерживать исходную область разреза:", new QLabel("Shift + перетаскивание", this));
    hotkeysLayout->addRow("Отменить текущий жест:", new QLabel("Esc", this));
    hotkeysLayout->addRow("Размер ластика:", new QLabel("[ / ] · Shift — шаг 4 · Ctrl/⌘ + колесо", this));
    hotkeysLayout->addRow("Переместить выбранные маски:", new QLabel("Alt/Option + ↑ / ↓ · Shift — в начало / конец", this));
    hotkeysLayout->addRow("Панорама статического изображения:", new QLabel("Пробел + перетаскивание · ПКМ / СКМ", this));
    hotkeysLayout->addRow("Вписать статическое изображение:", new QLabel("Ctrl/⌘ + 0", this));

    hotkeysLayout->addRow(new QLabel("<br><b>Слои (фокус в панели слоёв):</b>", this));
    hotkeysLayout->addRow("Добавить слой:", new QLabel(QKeySequence("Ctrl+Shift+N").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Дублировать активный слой:", new QLabel(QKeySequence("Ctrl+Shift+D").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Объединить выделенные слои:", new QLabel(QKeySequence("Ctrl+Shift+M").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Удалить активный слой:", new QLabel(QKeySequence("Ctrl+Shift+Delete").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Цвет выделения активного слоя:", new QLabel(QKeySequence("Ctrl+Shift+C").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Показать все слои:", new QLabel(QKeySequence("Ctrl+Shift+A").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Переименовать слой:", new QLabel(QKeySequence("F2").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Переименовать слой мышью:", new QLabel("Двойной щелчок по имени слоя", this));
    hotkeysLayout->addRow("Выбрать все слои:", new QLabel(QKeySequence(QKeySequence::SelectAll).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Перейти к соседнему слою:", new QLabel("↑ / ↓", this));
    hotkeysLayout->addRow("Выделить диапазон / переключить слой:", new QLabel("Shift + ЛКМ или ↑/↓; Ctrl + ЛКМ", this));
    hotkeysLayout->addRow("Переименовать слой с клавиатуры:", new QLabel(QKeySequence("Return").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Отменить переименование слоя:", new QLabel(QKeySequence("Esc").toString(QKeySequence::NativeText), this));

    hotkeysLayout->addRow(new QLabel("<br><b>Текущая строка списка объектов:</b>", this));
    hotkeysLayout->addRow("Видимость объекта или группы:", new QLabel(QKeySequence("Ctrl+Shift+H").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Блокировка выделения:", new QLabel(QKeySequence("Ctrl+L").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Включить / выключить экспорт:", new QLabel(QKeySequence("Ctrl+E").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Переименовать объект или группу:", new QLabel(QKeySequence("F2").toString(QKeySequence::NativeText), this));

    hotkeysLayout->addRow(new QLabel("<br><b>Добавление объектов:</b>", this));
    for (const auto &descriptor : FpgaSchemaRegistry::instance()->editorObjectCatalog())
        if (descriptor.creatableInMenu)
            hotkeysLayout->addRow(descriptor.title, new QLabel(QKeySequence(FpgaSchemaRegistry::instance()->creationShortcut(descriptor.typeName)).toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Добавить статическое изображение:", new QLabel(QKeySequence("Ctrl+I").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Добавить вращающееся изображение:", new QLabel(QKeySequence("Ctrl+Shift+I").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Проверить память ПЛИС:", new QLabel(QKeySequence("Ctrl+Alt+M").toString(QKeySequence::NativeText), this));

    hotkeysLayout->addRow(new QLabel("<br><b>ПЛИС:</b>", this));
    hotkeysLayout->addRow("Запустить режимы:", new QLabel(QKeySequence("Ctrl+Return").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Запустить режимы (цифровой Enter):", new QLabel(QKeySequence("Ctrl+Enter").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Остановить режимы:", new QLabel(QKeySequence("Ctrl+Shift+Return").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Остановить режимы (цифровой Enter):", new QLabel(QKeySequence("Ctrl+Shift+Enter").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("BIN dump:", new QLabel(QKeySequence("Ctrl+Alt+B").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Симулятор ПЛИС:", new QLabel(QKeySequence("Ctrl+Alt+F").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("UART:", new QLabel(QKeySequence("Ctrl+Alt+U").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Экспорт конфигурации ПЛИС:", new QLabel(QKeySequence("Ctrl+Alt+E").toString(QKeySequence::NativeText), this));

    hotkeysLayout->addRow(new QLabel("<br><b>Диалоги:</b>", this));
    hotkeysLayout->addRow("Выбор пути конфигурации:", new QLabel(QKeySequence("Alt+O").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Обновить список UART-портов:", new QLabel(QKeySequence("Alt+R").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Цвет фона нового проекта:", new QLabel(QKeySequence("Alt+C").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Цвет сетки (в настройках):", new QLabel(QKeySequence("Alt+G").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Цвет линий границ:", new QLabel(QKeySequence("Alt+C").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Цвет линий сетки:", new QLabel(QKeySequence("Alt+S").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Цвет линий объектов:", new QLabel(QKeySequence("Alt+O").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Сбросить все настройки:", new QLabel(QKeySequence("Alt+R").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Подтвердить / отменить:", new QLabel("Enter / Esc", this));
    hotkeysLayout->addRow("Вычислить выражение в числовом поле:", new QLabel("Enter / завершение редактирования", this));
    hotkeysLayout->addRow("Переход по полям / кнопки и флажки:", new QLabel("Tab / Shift+Tab; Space", this));

    hotkeysLayout->addRow(new QLabel("<br><b>Позиционирование самолета:</b>", this));
    hotkeysLayout->addRow("Автопилот (вкл/выкл):", new QLabel(QKeySequence("Ctrl+Alt+A").toString(QKeySequence::NativeText), this));
    hotkeysLayout->addRow("Курс ±0,05°:", new QLabel("← / →", this));
    hotkeysLayout->addRow("Курс ±1°:", new QLabel("Shift + ← / →", this));
    hotkeysLayout->addRow("Тангаж ±1 (yscreen):", new QLabel("↑ / ↓", this));
    hotkeysLayout->addRow("Тангаж ±10:", new QLabel("Shift + ↑ / ↓", this));
    hotkeysLayout->addRow("Высота ±0,25 м:", new QLabel("+ / − (также =)", this));
    hotkeysLayout->addRow("Высота ±10 м:", new QLabel("Shift + (+ / − / =)", this));
    hotkeysLayout->addRow("Высота ±100 м (на ползунке):", new QLabel("Page Up / Page Down", this));
    hotkeysLayout->addRow("Высота или курс колесом мыши:", new QLabel("Колесо; Shift + колесо — ускоренный шаг", this));
    hotkeysLayout->addRow("Координаты X/Y в числовых полях:", new QLabel("↑/↓ или колесо: 1/64 точки; с Shift: 1 точка", this));
    hotkeysLayout->addRow("Курс / высота / тангаж в числовых полях:", new QLabel("↑/↓ или колесо; с Shift — ускоренный шаг", this));
#ifdef Q_OS_MACOS
    auto *mouseModifierHint = new QLabel("В описаниях жестов с мышью Ctrl соответствует ⌘, Alt — ⌥.", this);
    mouseModifierHint->setWordWrap(true);
    hotkeysLayout->addRow(mouseModifierHint);
#endif
    auto *aircraftHint = new QLabel("Клавиши действуют при фокусе в панели позиционирования. "
        "В числовых полях сохраняется обычное редактирование. На основной клавиатуре «=» "
        "даёт точный набор высоты, Shift+= — ускоренный.", this);
    aircraftHint->setWordWrap(true);
    hotkeysLayout->addRow(aircraftHint);

    // Сочетания остаются целыми; ширину окна определяем по реальному шрифту темы.
    for (int row = 0; row < hotkeysLayout->rowCount(); ++row) {
        if (!hotkeysLayout->itemAt(row, QFormLayout::LabelRole)) continue;
        if (auto *item = hotkeysLayout->itemAt(row, QFormLayout::FieldRole))
            if (auto *label = qobject_cast<QLabel *>(item->widget())) label->setWordWrap(false);
    }
    hotkeysScroll->setWidget(hotkeysWidget);
    m_stackedWidget->addWidget(hotkeysScroll);

    connect(m_listWidget, &QListWidget::currentRowChanged, m_stackedWidget, &QStackedWidget::setCurrentIndex);
    m_listWidget->setCurrentRow(0);

    contentLayout->addWidget(m_listWidget);
    contentLayout->addWidget(m_stackedWidget);

    mainLayout->addLayout(contentLayout);

    auto *bottomLayout = new QHBoxLayout();
    bottomLayout->setSpacing(12);
    QPushButton *resetButton = new QPushButton("Сбросить все настройки", this);
    resetButton->setObjectName("ResetButton");
    resetButton->setShortcut(QKeySequence("Alt+R"));
    resetButton->setToolTip(tr("Сбросить все настройки (Alt+R)"));
    bottomLayout->addWidget(resetButton);
    bottomLayout->addStretch();

    QDialogButtonBox *buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, Qt::Horizontal, this);
    buttonBox->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Отмена"));

    bottomLayout->addWidget(buttonBox);
    mainLayout->addLayout(bottomLayout);

    connect(buttonBox, &QDialogButtonBox::accepted, this, &SettingsWindow::saveSettings);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &SettingsWindow::close);
    connect(resetButton, &QPushButton::clicked, this, &SettingsWindow::resetAllSettings);
}

void SettingsWindow::alignSettingsFields()
{
    int labelWidth = 0, fieldWidth = 0;
    for (auto *form : m_settingsForms) {
        for (int row = 0; row < form->rowCount(); ++row) {
            if (auto *item = form->itemAt(row, QFormLayout::LabelRole)) {
                auto *label = item->widget();
                label->setMinimumWidth(0);
                label->ensurePolished();
                labelWidth = qMax(labelWidth, label->sizeHint().width());
            }
            if (auto *item = form->itemAt(row, QFormLayout::FieldRole)) {
                if (auto *field = qobject_cast<QSpinBox *>(item->widget())) {
                    field->ensurePolished();
                    fieldWidth = qMax(fieldWidth, qMax(field->minimumWidth(), field->sizeHint().width()));
                }
            }
        }
    }
    for (auto *form : m_settingsForms) {
        for (int row = 0; row < form->rowCount(); ++row) {
            if (auto *item = form->itemAt(row, QFormLayout::LabelRole))
                item->widget()->setMinimumWidth(labelWidth);
            if (auto *item = form->itemAt(row, QFormLayout::FieldRole))
                if (auto *field = qobject_cast<QSpinBox *>(item->widget())) {
                    field->setMinimumWidth(fieldWidth);
                    field->setSizePolicy(QSizePolicy::Expanding, field->sizePolicy().verticalPolicy());
                }
        }
    }
}

void SettingsWindow::chooseColor(QColor *targetColor, QPushButton *button, const QString &title)
{
    if (!targetColor || !button)
        return;

    const QColor selectedColor = QColorDialog::getColor(*targetColor, this, title, QColorDialog::ShowAlphaChannel | QColorDialog::DontUseNativeDialog);
    if (selectedColor.isValid()) {
        *targetColor = selectedColor;
        updateColorButtonIcon(button, selectedColor);
    }
}

void SettingsWindow::updateColorButtonIcon(QPushButton *button, const QColor &color)
{
    if (!button)
        return;

    button->setIcon(AppearanceManager::instance()->colorSwatch("swatch.settings", color));
}

void SettingsWindow::showEvent(QShowEvent *event)
{
    loadSettings();
    ensurePolished();
    auto *hotkeys = findChild<QScrollArea *>("HotkeysScrollArea");
    if (hotkeys && hotkeys->widget()) {
        hotkeys->widget()->ensurePolished();
        hotkeys->widget()->layout()->activate();
        const int contentWidth = hotkeys->widget()->layout()->minimumSize().width();
        const auto margins = layout()->contentsMargins();
        const int requiredWidth = contentWidth + m_listWidget->minimumWidth()
            + margins.left() + margins.right() + 18 + 2 * hotkeys->frameWidth()
            + hotkeys->verticalScrollBar()->sizeHint().width();
        setMinimumWidth(qMax(720, requiredWidth));
        resize(qMax(width(), minimumWidth()), height());
    }
    QDialog::showEvent(event);
}

void SettingsWindow::loadSettings()
{
    auto settings = ApplicationSettings::create();
    m_autoLoadCheck->setChecked(settings.value("autoLoad", false).toBool());
    m_fastMoveStepSpin->setValue(ApplicationSettings::fastMoveStep());
    m_fpgaParameterArraySizeSpin->setValue(ApplicationSettings::fpgaParameterArraySize());
    m_staticGroupPixelsSpin->setValue(ApplicationSettings::staticGroupPixels());
    m_staticGroupElementsSpin->setValue(ApplicationSettings::staticGroupElements());
    m_symbolPixelsSpin->setValue(ApplicationSettings::symbolPixels());

    m_gridStepSpin->setValue(qBound(1, settings.value("gridStep", 10).toInt(), 1000));
    m_currentGridColor = QColor(settings.value("gridColor", AppearanceManager::instance()->color("workspace.grid").name(QColor::HexArgb)).toString());
    m_currentSnapCanvasColor = QColor(settings.value("snapCanvasGuideColor", AppearanceManager::instance()->color("workspace.snapCanvas").name(QColor::HexArgb)).toString());
    m_currentSnapGridColor = QColor(settings.value("snapGridGuideColor", AppearanceManager::instance()->color("workspace.snapGrid").name(QColor::HexArgb)).toString());
    m_currentSnapObjectColor = QColor(settings.value("snapObjectGuideColor", AppearanceManager::instance()->color("workspace.snapObject").name(QColor::HexArgb)).toString());
    auto *project = ProjectManager::instance();
    if (project->getCanvasWidth() > 0 && project->getCanvasHeight() > 0) {
        m_gridStepSpin->setValue(project->gridStep());
        m_currentGridColor = project->gridColor();
        m_currentSnapCanvasColor = project->snapCanvasGuideColor();
        m_currentSnapGridColor = project->snapGridGuideColor();
        m_currentSnapObjectColor = project->snapObjectGuideColor();
    }
    updateColorButtonIcon(m_gridColorButton, m_currentGridColor);
    updateColorButtonIcon(m_snapCanvasColorButton, m_currentSnapCanvasColor);
    updateColorButtonIcon(m_snapGridColorButton, m_currentSnapGridColor);
    updateColorButtonIcon(m_snapObjectColorButton, m_currentSnapObjectColor);
}

void SettingsWindow::saveSettings()
{
    auto settings = ApplicationSettings::create();
    settings.setValue("autoLoad", m_autoLoadCheck->isChecked());
    settings.setValue("editor/fastMoveStep", m_fastMoveStepSpin->value());
    settings.setValue("fpga/parameterArraySize", m_fpgaParameterArraySizeSpin->value());
    settings.setValue("fpga/staticGroupPixels", m_staticGroupPixelsSpin->value());
    settings.setValue("fpga/staticGroupElements", m_staticGroupElementsSpin->value());
    settings.setValue("fpga/symbolPixels", m_symbolPixelsSpin->value());
    settings.setValue("gridStep", m_gridStepSpin->value());
    settings.setValue("gridColor", m_currentGridColor.name(QColor::HexArgb));
    settings.setValue("snapCanvasGuideColor", m_currentSnapCanvasColor.name(QColor::HexArgb));
    settings.setValue("snapGridGuideColor", m_currentSnapGridColor.name(QColor::HexArgb));
    settings.setValue("snapObjectGuideColor", m_currentSnapObjectColor.name(QColor::HexArgb));

    AppearanceManager::instance()->applyAvionixTheme();
    ProjectManager::instance()->reloadGlobalSettings();

    accept();
}

void SettingsWindow::resetAllSettings()
{
    auto settings = ApplicationSettings::create();
    settings.clear();

    AppearanceManager::instance()->applyAvionixTheme();
    ProjectManager::instance()->reloadGlobalSettings();
    loadSettings();

    emit settingsReset();
}
