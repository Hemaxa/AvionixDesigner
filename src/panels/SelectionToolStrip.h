// SelectionToolStrip - компактная вертикальная панель быстрых действий над выделением.

#pragma once

#include "BasePanel.h"

#include <QList>
#include <QPointer>

class QToolButton;
class QGridLayout;
class QScrollArea;

// SelectionToolStrip - компактная вертикальная панель быстрых действий над выделением.
class SelectionToolStrip : public BasePanel
{
    Q_OBJECT

public:
    // ActionId - команды выравнивания объектов и изменения порядка их отображения.
    enum ActionId
    {
        AlignTop = 0,
        AlignVCenter,
        AlignBottom,
        AlignLeft,
        AlignHCenter,
        AlignRight,
        SendToFront,
        SendToBack
    };

    explicit SelectionToolStrip(QWidget *parent = nullptr);
    int columnCount() const { return m_columns; }
    void setColumnCount(int columns);

public slots:
    // включает или выключает команды, которым нужно выделение
    void setSelectionActive(bool active);
    // включает кнопки undo/redo по состоянию истории проекта
    void setHistoryAvailable(bool canUndo, bool canRedo);
    // включает кнопку вставки по состоянию внутреннего буфера обмена
    void setPasteAvailable(bool canPaste);
    void setSymmetryAvailable(bool available);
    void setCopyAvailable(bool available);

signals:
    void columnCountChanged(int columns);
    // запрашивает выравнивание или изменение порядка слоёв
    void alignRequested(int actionId);
    // запрашивает отмену последнего действия
    void undoRequested();
    // запрашивает повтор отменённого действия
    void redoRequested();
    // запрашивает копирование выделенных объектов
    void copyRequested();
    // запрашивает вставку объектов
    void pasteRequested();
    // запрашивает удаление выделенных объектов
    void deleteRequested();
    // запрашивает создание редакторской группы
    void groupRequested();
    // запрашивает удаление редакторской группы
    void ungroupRequested();
    void mergeStaticRequested();
    void symmetryRequested(Qt::Orientation orientation);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void rebuildGrid();
    void updatePanelWidth();
    // создаёт кнопку панели быстрых действий с иконкой и подсказкой
    QToolButton* createActionButton(const QString &iconPath, const QString &toolTip, const QString &shortcutText = QString());

    QList<QToolButton*> m_selectionButtons;
    QList<QToolButton*> m_actionButtons;
    QGridLayout *m_grid = nullptr;
    QScrollArea *m_scroll = nullptr;
    int m_columns = 1;
    qreal m_resizeAnchor = 0;
    bool m_resizing = false;
    QPointer<QWidget> m_resizeOwner;
    QList<QToolButton*> m_symmetryButtons;
    QToolButton *m_undoButton = nullptr;
    QToolButton *m_redoButton = nullptr;
    QToolButton *m_copyButton = nullptr;
    QToolButton *m_pasteButton = nullptr;
    QToolButton *m_deleteButton = nullptr;
};
