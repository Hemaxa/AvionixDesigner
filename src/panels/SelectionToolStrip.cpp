// SelectionToolStrip - компактная вертикальная панель быстрых действий над выделением.

#include "SelectionToolStrip.h"

#include <QIcon>
#include <QScrollArea>
#include <QToolButton>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QMouseEvent>
#include <QStyle>
#include "ApplicationSettings.h"
#include <utility>

SelectionToolStrip::SelectionToolStrip(QWidget *parent) : BasePanel(parent)
{
    setPanelName("SelectionToolStrip");
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);

    auto *outer = new QHBoxLayout(this);
    outer->setSpacing(2);
    m_resizeGrip = new QWidget(this);
    m_resizeGrip->setObjectName("SelectionToolResizeGrip");
    m_resizeGrip->setFixedWidth(6);
    m_resizeGrip->setCursor(Qt::SplitHCursor);
    m_resizeGrip->setToolTip(tr("Потяните влево — два столбца, вправо — один"));
    m_resizeGrip->setAccessibleName(tr("Ширина панели инструментов"));
    m_resizeGrip->installEventFilter(this);
    outer->addWidget(m_resizeGrip);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea(this);

    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body = new QWidget;
    m_grid = new QGridLayout(body);
    m_grid->setSizeConstraint(QLayout::SetMinimumSize);
    scroll->setWidget(body);
    outer->addWidget(scroll);
    m_grid->setContentsMargins(4, 8, 4, 8);
    m_grid->setSpacing(8);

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
    while (auto *item = m_grid->takeAt(0)) delete item;
    for (int row = 0; row < oldRows; ++row) m_grid->setRowStretch(row, 0);
    const int mainCount = m_actionButtons.size() - 3;
    for (int i = 0; i < mainCount; ++i)
        m_grid->addWidget(m_actionButtons[i], i / m_columns, i % m_columns, Qt::AlignHCenter);
    const int spacer = (mainCount + m_columns - 1) / m_columns;
    m_grid->setRowStretch(spacer, 1);
    for (int i = mainCount; i < m_actionButtons.size(); ++i)
        m_grid->addWidget(m_actionButtons[i], spacer + 1 + (i - mainCount) / m_columns,
                          (i - mainCount) % m_columns, Qt::AlignHCenter);
    m_grid->invalidate();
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
    if (watched != m_resizeGrip) return BasePanel::eventFilter(watched, event);
    if (event->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton) {
            m_resizing = true;
            m_resizeAnchor = mouse->globalPosition().x();
            return true;
        }
    } else if (event->type() == QEvent::MouseMove && m_resizing) {
        const auto x = static_cast<QMouseEvent *>(event)->globalPosition().x();
        const auto delta = m_resizeAnchor - x;
        if ((m_columns == 1 && delta > 24) || (m_columns == 2 && delta < -24)) {
            m_resizeAnchor = x;
            setColumnCount(m_columns == 1 ? 2 : 1);
        }
        return true;
    } else if (event->type() == QEvent::MouseButtonRelease) {
        if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
            m_resizing = false;
            return true;
        }
    } else if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide) {
        m_resizing = false;
    }
    return BasePanel::eventFilter(watched, event);
}
