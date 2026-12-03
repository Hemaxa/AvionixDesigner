// SelectionToolStrip - компактная вертикальная панель быстрых действий над выделением.

#include "SelectionToolStrip.h"

#include <QIcon>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QMouseEvent>
#include <QStyle>
#include "ApplicationSettings.h"
#include "AppearanceManager.h"
#include <utility>

SelectionToolStrip::SelectionToolStrip(QWidget *parent) : BasePanel(parent)
{
    setPanelName("SelectionToolStrip");
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);

    auto *outer = new QHBoxLayout(this);
    outer->setSpacing(0);
    setToolTip(tr("Потяните левый край панели: влево — два столбца, вправо — один"));
    outer->setContentsMargins(0, 0, 0, 0);
    m_scroll = new QScrollArea(this);

    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body = new QWidget;
    m_grid = new QGridLayout(body);
    m_grid->setSizeConstraint(QLayout::SetMinimumSize);
    m_scroll->setWidget(body);
    outer->addWidget(m_scroll);
    m_grid->setContentsMargins(4, 4, 4, 4);
    m_grid->setSpacing(4);
    connect(m_scroll->verticalScrollBar(), &QScrollBar::rangeChanged,
            this, &SelectionToolStrip::updatePanelWidth);
    connect(AppearanceManager::instance(), &AppearanceManager::styleChanged, this, [this] {
        QTimer::singleShot(0, this, &SelectionToolStrip::updatePanelWidth);
    });

    m_undoButton = createActionButton(QStringLiteral(":/icons/icons/selection/undo.svg"), QStringLiteral("Отменить"), QStringLiteral("Ctrl+Z"));
    connect(m_undoButton, &QToolButton::clicked, this, &SelectionToolStrip::undoRequested);

    m_redoButton = createActionButton(QStringLiteral(":/icons/icons/selection/redo.svg"), QStringLiteral("Повторить"), QStringLiteral("Ctrl+Y"));
    connect(m_redoButton, &QToolButton::clicked, this, &SelectionToolStrip::redoRequested);

    auto *frontButton = createActionButton(QStringLiteral(":/icons/icons/selection/send-front.svg"), QStringLiteral("Переместить на передний план"), QStringLiteral("Ctrl+]"));
    connect(frontButton, &QToolButton::clicked, this, [this]() {
        emit alignRequested(SendToFront);
    });
    m_selectionButtons.append(frontButton);

    auto *backButton = createActionButton(QStringLiteral(":/icons/icons/selection/send-back.svg"), QStringLiteral("Переместить на задний план"), QStringLiteral("Ctrl+["));
    connect(backButton, &QToolButton::clicked, this, [this]() {
        emit alignRequested(SendToBack);
    });
    m_selectionButtons.append(backButton);

    auto *groupButton = createActionButton(QStringLiteral(":/icons/icons/selection/group.svg"), QStringLiteral("Сгруппировать"), QStringLiteral("Ctrl+G"));
    connect(groupButton, &QToolButton::clicked, this, &SelectionToolStrip::groupRequested);
    m_selectionButtons.append(groupButton);

    auto *ungroupButton = createActionButton(QStringLiteral(":/icons/icons/selection/ungroup.svg"), QStringLiteral("Разгруппировать"), QStringLiteral("Ctrl+Shift+G"));
    connect(ungroupButton, &QToolButton::clicked, this, &SelectionToolStrip::ungroupRequested);
    m_selectionButtons.append(ungroupButton);

    for (const auto orientation : {Qt::Vertical, Qt::Horizontal}) {
        const bool vertical = orientation == Qt::Vertical;
        auto *button = createActionButton(vertical ? QStringLiteral(":/icons/icons/selection/symmetry-vertical.svg")
                                                  : QStringLiteral(":/icons/icons/selection/symmetry-horizontal.svg"),
            vertical ? tr("Создать симметрию относительно вертикальной оси") : tr("Создать симметрию относительно горизонтальной оси"));
        button->setObjectName(vertical ? "VerticalSymmetryButton" : "HorizontalSymmetryButton");
        connect(button, &QToolButton::clicked, this, [this, orientation] { emit symmetryRequested(orientation); });
        m_symmetryButtons.append(button);
    }

    auto *mergeButton = createActionButton(QStringLiteral(":/icons/icons/selection/merge-static.svg"),
        QStringLiteral("Объединить в статическое изображение"), QStringLiteral("Ctrl+Alt+G"));
    mergeButton->setObjectName("MergeStaticButton");
    connect(mergeButton, &QToolButton::clicked, this, &SelectionToolStrip::mergeStaticRequested);
    m_selectionButtons.append(mergeButton);

    // ActionDef - иконка, подпись, сочетание клавиш и команда кнопки выравнивания.
    struct ActionDef
    {
        QString iconPath;
        QString toolTip;
        QString shortcut;
        int id;
    };

    const QList<ActionDef> actions = {
        {QStringLiteral(":/icons/icons/selection/align-top.svg"), QStringLiteral("Выровнять по верхнему краю"), QStringLiteral("Ctrl+Alt+Up"), AlignTop},
        {QStringLiteral(":/icons/icons/selection/align-vcenter.svg"), QStringLiteral("Выровнять по вертикальному центру"), QStringLiteral("Ctrl+Alt+V"), AlignVCenter},
        {QStringLiteral(":/icons/icons/selection/align-bottom.svg"), QStringLiteral("Выровнять по нижнему краю"), QStringLiteral("Ctrl+Alt+Down"), AlignBottom},
        {QStringLiteral(":/icons/icons/selection/align-left.svg"), QStringLiteral("Выровнять по левому краю"), QStringLiteral("Ctrl+Alt+Left"), AlignLeft},
        {QStringLiteral(":/icons/icons/selection/align-hcenter.svg"), QStringLiteral("Выровнять по горизонтальному центру"), QStringLiteral("Ctrl+Alt+H"), AlignHCenter},
        {QStringLiteral(":/icons/icons/selection/align-right.svg"), QStringLiteral("Выровнять по правому краю"), QStringLiteral("Ctrl+Alt+Right"), AlignRight}
    };

    for (const auto &action : actions) {
        auto *button = createActionButton(action.iconPath, action.toolTip, action.shortcut);
        connect(button, &QToolButton::clicked, this, [this, id = action.id]() {
            emit alignRequested(id);
        });
        m_selectionButtons.append(button);
    }

    m_copyButton = createActionButton(QStringLiteral(":/icons/icons/selection/copy.svg"), QStringLiteral("Копировать"), QStringLiteral("Ctrl+C"));
    connect(m_copyButton, &QToolButton::clicked, this, &SelectionToolStrip::copyRequested);
    m_selectionButtons.append(m_copyButton);

    m_pasteButton = createActionButton(QStringLiteral(":/icons/icons/selection/paste.svg"), QStringLiteral("Вставить"), QStringLiteral("Ctrl+V"));
    connect(m_pasteButton, &QToolButton::clicked, this, &SelectionToolStrip::pasteRequested);

    m_deleteButton = createActionButton(QStringLiteral(":/icons/icons/selection/delete.svg"), QStringLiteral("Удалить объект"), QStringLiteral("Delete / Backspace"));
    connect(m_deleteButton, &QToolButton::clicked, this, &SelectionToolStrip::deleteRequested);
    m_selectionButtons.append(m_deleteButton);

    m_columns = ApplicationSettings::create().value("editor/toolStripColumns", 1).toInt() == 2 ? 2 : 1;
    setProperty("columns", m_columns);
    rebuildGrid();
    setSelectionActive(false);
    setHistoryAvailable(false, false);
    setPasteAvailable(false);
    setSymmetryAvailable(false);
    // Край перехватывает мышь поверх существующего содержимого, не занимая места.
    installEventFilter(this);
    setMouseTracking(true);
    for (auto *widget : findChildren<QWidget *>()) {
        widget->setMouseTracking(true);
        widget->installEventFilter(this);
    }
}

void SelectionToolStrip::setSymmetryAvailable(bool available)
{
    for (auto *button : m_symmetryButtons) {
        button->setEnabled(available);
        button->setToolTip((button == m_symmetryButtons.first()
            ? tr("Создать симметрию относительно вертикальной оси") : tr("Создать симметрию относительно горизонтальной оси"))
            + (available ? QString() : tr("\nВыберите исходные объекты. Текст, авиагоризонт, 3D-вид и зависимые копии не поддерживаются.")));
    }
}

void SelectionToolStrip::setCopyAvailable(bool available)
{
    m_copyButton->setEnabled(available);
}

void SelectionToolStrip::setSelectionActive(bool active)
{
    for (QToolButton *button : std::as_const(m_selectionButtons)) {
        button->setEnabled(active);
    }
}

void SelectionToolStrip::setHistoryAvailable(bool canUndo, bool canRedo)
{
    if (m_undoButton)
        m_undoButton->setEnabled(canUndo);
    if (m_redoButton)
        m_redoButton->setEnabled(canRedo);
}

void SelectionToolStrip::setPasteAvailable(bool canPaste)
{
    if (m_pasteButton)
        m_pasteButton->setEnabled(canPaste);
}

QToolButton* SelectionToolStrip::createActionButton(const QString &iconPath, const QString &toolTip, const QString &shortcutText)
{
    auto *button = new QToolButton(this);
    button->setObjectName("SelectionToolButton");
    button->setIcon(QIcon(iconPath));
    button->setToolTip(shortcutText.isEmpty() ? toolTip : QStringLiteral("%1 (%2)").arg(toolTip, shortcutText));
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_actionButtons.append(button);
    return button;
}

void SelectionToolStrip::rebuildGrid()
{
    const int oldRows = m_grid->rowCount();
    const int oldColumns = m_grid->columnCount();
    while (auto *item = m_grid->takeAt(0)) delete item;
    for (int row = 0; row < oldRows; ++row) m_grid->setRowStretch(row, 0);
    for (int column = 0; column < oldColumns; ++column) m_grid->setColumnStretch(column, 0);
    for (int i = 0; i < m_actionButtons.size(); ++i)
        m_grid->addWidget(m_actionButtons[i], i / m_columns, i % m_columns, Qt::AlignHCenter);
    m_grid->setRowStretch((m_actionButtons.size() + m_columns - 1) / m_columns, 1);
    m_grid->setColumnStretch(m_columns, 1);
    m_grid->invalidate();
    updatePanelWidth();
}

void SelectionToolStrip::updatePanelWidth()
{
    // Под полосу прокрутки отводим место только при непустом диапазоне.
    const auto *bar = m_scroll->verticalScrollBar();
    const int scrollbarWidth = bar->maximum() > bar->minimum() ? bar->sizeHint().width() : 0;
    const int panelWidth = m_grid->minimumSize().width() + 2 * m_scroll->frameWidth() + scrollbarWidth;
    if (minimumWidth() != panelWidth || maximumWidth() != panelWidth) {
        setFixedWidth(panelWidth);
        updateGeometry();
    }
}

void SelectionToolStrip::setColumnCount(int columns)
{
    columns = qBound(1, columns, 2);
    if (m_columns == columns) return;
    m_columns = columns;
    setProperty("columns", columns);
    style()->unpolish(this);
    style()->polish(this);
    rebuildGrid();
    updateGeometry();
    ApplicationSettings::create().setValue("editor/toolStripColumns", columns);
    emit columnCountChanged(columns);
}

bool SelectionToolStrip::eventFilter(QObject *watched, QEvent *event)
{
    auto *widget = qobject_cast<QWidget *>(watched);
    if (!widget) return BasePanel::eventFilter(watched, event);
    if (event->type() == QEvent::Leave && !m_resizing) widget->unsetCursor();
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        const auto local = mapFromGlobal(mouse->globalPosition().toPoint());
        const bool edge = local.x() >= 0 && local.x() < 5;
        if (edge || m_resizing) widget->setCursor(Qt::SplitHCursor);
        else widget->unsetCursor();
        if (event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton && edge) {
            m_resizing = true;
            m_resizeOwner = widget;
            m_resizeAnchor = mouse->globalPosition().x();
            return true;
        }
        if (event->type() == QEvent::MouseMove && m_resizing) {
            const auto x = mouse->globalPosition().x();
            const auto delta = m_resizeAnchor - x;
            if ((m_columns == 1 && delta > 24) || (m_columns == 2 && delta < -24)) {
                m_resizeAnchor = x;
                setColumnCount(m_columns == 1 ? 2 : 1);
            }
            return true;
        }
    } else if (event->type() == QEvent::MouseButtonRelease && m_resizing) {
        if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
            m_resizing = false;
            m_resizeOwner.clear();
            widget->unsetCursor();
            return true;
        }
    } else if ((event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide)
               && (widget == m_resizeOwner || widget == this)) {
        m_resizing = false;
        m_resizeOwner.clear();
    }
    return BasePanel::eventFilter(watched, event);
}
