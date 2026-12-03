// ViewportPanel - панель рабочей области приложения.

#include "ViewportPanel.h"
#include "CanvasGeometry.h"
#include "SpacingGuidePainter.h"
#include "ProjectManager.h"
#include "AppearanceManager.h"
#include "DashedLineObject.h"
#include "ImageObject.h"
#include "RotationObject.h"
#include "PitchScaleObject.h"
#include "BankScaleObject.h"
#include "ApplicationSettings.h"
#include "EditorGestures.h"
#include <cmath>
#include <algorithm>
#include <QPainter>
#include <QApplication>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QCursor>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QLineF>
#include <QMimeData>
#include <QPalette>
#include <QSet>
#include <QUrl>
#include <QVector>
#include <QMenu>
#include "BaseObject.h"
#include <QtMath>

namespace {
QVector<QPointF> selectionHandles(const QPolygonF &polygon)
{
    if (polygon.size() < 4) return {};
    return {polygon[0], (polygon[0] + polygon[1]) / 2, polygon[1], (polygon[1] + polygon[2]) / 2,
            polygon[2], (polygon[2] + polygon[3]) / 2, polygon[3], (polygon[3] + polygon[0]) / 2};
}

QPointF rotationHandle(const QPolygonF &polygon, double distance)
{
    const QPointF edge = polygon[1] - polygon[0];
    const double length = std::hypot(edge.x(), edge.y());
    return (polygon[0] + polygon[1]) / 2 + (length > 0 ? QPointF(edge.y(), -edge.x()) * (distance / length) : QPointF());
}

QPointF constrainedResizeDeltaToCanvas(const QRectF &bounds, int edgeFlags, const QPointF &delta, int canvasW, int canvasH)
{
    QPointF constrained = delta;

    if (edgeFlags & 1)
        constrained.setX(qMax(constrained.x(), -bounds.left()));
    if (edgeFlags & 2)
        constrained.setX(qMin(constrained.x(), static_cast<double>(canvasW) - bounds.right()));
    if (edgeFlags & 4)
        constrained.setY(qMax(constrained.y(), -bounds.top()));
    if (edgeFlags & 8)
        constrained.setY(qMin(constrained.y(), static_cast<double>(canvasH) - bounds.bottom()));

    return constrained;
}

QPointF clampedPointToCanvas(const QPointF &point, int canvasW, int canvasH)
{
    return QPointF(
        qBound(0.0, point.x(), static_cast<double>(canvasW)),
        qBound(0.0, point.y(), static_cast<double>(canvasH))
    );
}

}

ViewportPanel::ViewportPanel(QWidget *parent)
    : BasePanel(parent)
    , m_scale(1.0)
    , m_offsetX(0)
    , m_offsetY(0)
{
    // устанавливаем имя для стилизации через QSS
    setPanelName("ViewportPanel");
    m_selectionColor = AppearanceManager::instance()->color("accent");

    setMinimumSize(200, 150);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    m_objectPickTimer.setSingleShot(true);
    connect(&m_objectPickTimer, &QTimer::timeout, this, &ViewportPanel::showObjectPicker);
    connect(ProjectManager::instance(), &ProjectManager::projectLoaded, this, &ViewportPanel::resetObjectPick);
    connect(ProjectManager::instance(), &ProjectManager::projectChanged, this, &ViewportPanel::resetObjectPick);
    connect(ProjectManager::instance(), &ProjectManager::editorLayerViewChanged, this, &ViewportPanel::resetObjectPick);
    setToolTip(tr("Повторные щелчки в одной точке — перебрать объекты сверху вниз. Удержание ЛКМ без движения — список объектов под курсором. Alt/Option перед перетаскиванием выделения — переместить копию. При перетаскивании: Shift — движение по одной оси, Alt/Option после начала обычного движения — временно отключить привязки. Равные промежутки показываются автоматически при привязке к объектам. Shift при изменении размера — сохранить пропорции. Shift при повороте — шаг 15°. Ctrl при повороте — шаг 90°. %1 внутри выделенного вращающегося объекта — поставить центр вращения.").arg(EditorGestures::rotationPivotShortcut()));

    // подключаемся к сигналу загрузки проекта
    connect(ProjectManager::instance(), &ProjectManager::projectLoaded, this, QOverload<>::of(&QWidget::update));

    connect(ProjectManager::instance(), &ProjectManager::projectChanged, this, [this]() {
        const auto previous = m_selectedIndexes;
        setSelectedIndexes(previous);
        if (previous != m_selectedIndexes) {
            emit objectSelected(m_selectedIndex);
            emit selectionChanged(m_selectedIndexes);
        }
    });

    connect(ProjectManager::instance(), &ProjectManager::editorLayerViewChanged, this, [this]() {
        const auto previous = m_selectedIndexes;
        setSelectedIndexes(previous);
        clearSnapGuides();
        if (previous != m_selectedIndexes) {
            m_dragMode = None;
            emit objectSelected(m_selectedIndex);
            emit selectionChanged(m_selectedIndexes);
        }
        update();
    });

    connect(ProjectManager::instance(), &ProjectManager::editorLayerObjectsChanged, this, [this]() {
        setSelectedIndexes({});
        m_dragMode = None;
        clearSnapGuides();
        emit objectSelected(-1);
        emit selectionChanged({});
        update();
    });

    connect(ProjectManager::instance(), &ProjectManager::editorViewStateChanged, this, &ViewportPanel::restoreViewState);
    restoreViewState();

    // подключаемся к сигналу смены темы для перерисовки
    connect(AppearanceManager::instance(), &AppearanceManager::styleChanged, this, QOverload<>::of(&QWidget::update));
}

double ViewportPanel::getScale() const
{
    return m_scale;
}

void ViewportPanel::resetView()
{
    resetObjectPick();
    // сбрасываем все параметры вида
    m_scale = 1.0;
    m_offsetX = 0;
    m_offsetY = 0;
    storeViewState();
    update();
}

QPointF ViewportPanel::pastePosition() const
{
    const QPoint local = mapFromGlobal(QCursor::pos());
    const auto *project = ProjectManager::instance();
    const QPointF center(project->getCanvasWidth() / 2.0, project->getCanvasHeight() / 2.0);
    return rect().contains(local)
        ? clampedPointToCanvas(mapToCanvas(local), project->getCanvasWidth(), project->getCanvasHeight())
        : center;
}

void ViewportPanel::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && m_pickPending) {
        resetObjectPick();
        m_suppressPickRelease = true;
        m_dragMode = None;
        event->accept(); return;
    }
    if (event->key() == Qt::Key_Escape && m_dragMode == Move && (m_dragDuplicatePending || m_dragDuplicating)) {
        const bool duplicated = m_dragDuplicating;
        const auto selection = m_dragOriginalSelection;
        m_dragMode = None; m_dragDuplicatePending = m_dragDuplicating = false;
        m_dragHistoryRecorded = m_dragEditedObjects = false;
        m_dragStartObjectBounds.clear(); clearSnapGuides();
        if (duplicated) ProjectManager::instance()->cancelObjectEdit();
        setSelectedIndexes(selection);
        emit objectSelected(m_selectedIndex); emit selectionChanged(m_selectedIndexes);
        update(); event->accept(); return;
    }
    if (m_dragMode == Move && (event->key() == Qt::Key_Shift || event->key() == Qt::Key_Alt)) {
        updateMoveDrag(event->modifiers() | (event->key() == Qt::Key_Shift ? Qt::ShiftModifier : Qt::AltModifier));
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && m_dragMode == SymmetryAxisMove) {
        const bool edited = m_dragHistoryRecorded;
        m_dragMode = None; m_dragAxisId = -1; m_dragHistoryRecorded = m_dragEditedObjects = false;
        if (edited) ProjectManager::instance()->undo();
        update(); event->accept(); return;
    }
    if (m_dragMode != None || m_selectedIndexes.isEmpty()
        || (event->modifiers() & ~Qt::ShiftModifier)) {
        BasePanel::keyPressEvent(event);
        return;
    }
    const int step = event->modifiers().testFlag(Qt::ShiftModifier) ? ApplicationSettings::fastMoveStep() : 1;
    QPointF delta;
    switch (event->key()) {
    case Qt::Key_Left: delta.setX(-step); break;
    case Qt::Key_Right: delta.setX(step); break;
    case Qt::Key_Up: delta.setY(-step); break;
    case Qt::Key_Down: delta.setY(step); break;
    default: BasePanel::keyPressEvent(event); return;
    }
    auto *project = ProjectManager::instance();
    const auto movable = movableSelection();
    if (movable.isEmpty()) { event->accept(); return; }
    QRectF bounds;
    for (int index : movable) bounds = bounds.isNull() ? project->getObjectAt(index)->canvasConstraintRect() : bounds.united(project->getObjectAt(index)->canvasConstraintRect());
    delta = CanvasGeometry::constrainMove(bounds, delta,
        project->getCanvasWidth(), project->getCanvasHeight());
    delta = project->constrainSymmetryMove(movable, delta);
    event->accept();
    if (qFuzzyIsNull(delta.x()) && qFuzzyIsNull(delta.y())) return;
    project->recordObjectEdit();
    for (int index : movable) {
        const auto object = project->getObjectAt(index);
        if (object) object->moveBy(delta.x(), delta.y());
    }
    project->finishObjectEdit();
    clearSnapGuides();
    emit objectChanged();
    update();
}

void ViewportPanel::keyReleaseEvent(QKeyEvent *event)
{
    if (m_dragMode == Move && (event->key() == Qt::Key_Shift || event->key() == Qt::Key_Alt)) {
        updateMoveDrag(event->modifiers() & ~(event->key() == Qt::Key_Shift ? Qt::ShiftModifier : Qt::AltModifier));
        event->accept();
        return;
    }
    BasePanel::keyReleaseEvent(event);
}

void ViewportPanel::setSelectedIndex(int index)
{
    setSelectedIndexes(index >= 0 ? QList<int>{index} : QList<int>{});
}

void ViewportPanel::setSelectedIndexes(const QList<int> &indexes)
{
    QList<int> normalized;
    QSet<int> seen;
    const int objectCount = ProjectManager::instance()->getObjectCount();

    for (int index : indexes) {
        if (index < 0 || index >= objectCount || seen.contains(index))
            continue;
        const auto object = ProjectManager::instance()->getObjectAt(index);
        if (object->isSelectionLocked() || !ProjectManager::instance()->isObjectVisibleInEditor(object.data()))
            continue;
        seen.insert(index);
        normalized.append(index);
    }

    if (m_selectedIndexes == normalized)
        return;

    m_selectedIndexes = normalized;
    m_selectedIndex = normalized.size() == 1 ? normalized.first() : -1;
    update();
}

QPointF ViewportPanel::mapToCanvas(const QPoint &widgetPoint) const
{
    auto pm = ProjectManager::instance();
    double canvasW = pm->getCanvasWidth();
    double canvasH = pm->getCanvasHeight();

    double scaleX = static_cast<double>(width()) / canvasW;
    double scaleY = static_cast<double>(height()) / canvasH;
    double fitScale = qMin(scaleX, scaleY) * 0.95;
    double totalScale = fitScale * m_scale;

    double offsetX = (width() - canvasW * totalScale) / 2.0 + m_offsetX;
    double offsetY = (height() - canvasH * totalScale) / 2.0 + m_offsetY;

    return QPointF((widgetPoint.x() - offsetX) / totalScale, (widgetPoint.y() - offsetY) / totalScale);
}

double ViewportPanel::currentTotalScale() const
{
    auto pm = ProjectManager::instance();
    const double canvasW = qMax(1, pm->getCanvasWidth());
    const double canvasH = qMax(1, pm->getCanvasHeight());

    const double scaleX = static_cast<double>(width()) / canvasW;
    const double scaleY = static_cast<double>(height()) / canvasH;
    const double fitScale = qMin(scaleX, scaleY) * 0.95;

    return qMax(0.001, fitScale * m_scale);
}

double ViewportPanel::handleSizeInCanvas() const
{
    return AppearanceManager::instance()->number("viewport.handleSize") / currentTotalScale();
}

void ViewportPanel::drawManipulators(QPainter &painter, const QPolygonF &polygon, bool canResize, bool canRotate)
{
    if (polygon.size() < 4) return;
    painter.save();

    // Рамка выделения
    QPen dashPen = AppearanceManager::instance()->pen("pen.selection", m_selectionColor);
    dashPen.setCosmetic(true);
    painter.setPen(dashPen);
    painter.setBrush(Qt::NoBrush);
    painter.drawPolygon(polygon);

    const double size = handleSizeInCanvas();
    const double half = size / 2.0;

    if (canResize) {
        // Маркеры ресайза
        painter.setPen(m_selectionColor);
        painter.setBrush(AppearanceManager::instance()->color("viewport.handle"));

        auto drawHandle = [&](double x, double y) {
            painter.drawRect(QRectF(x - half, y - half, size, size));
        };

        for (const auto &point : selectionHandles(polygon)) drawHandle(point.x(), point.y());
    }

    // Маркер поворота
    if (canRotate) {
        const auto handle = rotationHandle(polygon, size * 3);
        painter.drawLine((polygon[0] + polygon[1]) / 2, handle);
        painter.setBrush(m_selectionColor);
        painter.drawEllipse(handle, half, half);
    }

    painter.restore();
}

void ViewportPanel::drawRotationPivot(QPainter &painter, const BaseObject *object)
{
    const auto center = object->rotationCenter();
    if (!qIsFinite(center.x()) || !qIsFinite(center.y())) return;
    const double scale = currentTotalScale(), radius = AppearanceManager::instance()->number("viewport.pivotRadius") / scale, arm = AppearanceManager::instance()->number("viewport.pivotArm") / scale;
    painter.save();
    QPen pen = AppearanceManager::instance()->pen("pen.medium", m_selectionColor); pen.setCosmetic(true); painter.setPen(pen);
    painter.setBrush(palette().color(QPalette::Window));
    painter.drawEllipse(center, radius, radius);
    painter.drawLine(center + QPointF(-arm, 0), center + QPointF(arm, 0));
    painter.drawLine(center + QPointF(0, -arm), center + QPointF(0, arm));
    painter.restore();
}

void ViewportPanel::drawDashedLineEndpointManipulators(QPainter &painter, const DashedLineObject *line)
{
    if (!line)
        return;

    painter.save();

    QPen guidePen = AppearanceManager::instance()->pen("pen.selection", m_selectionColor);
    guidePen.setCosmetic(true);
    painter.setPen(guidePen);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(line->getBoundingRect());

    const double size = handleSizeInCanvas();
    const double radius = size * AppearanceManager::instance()->number("viewport.endpointRadiusRatio");

    QPen endpointPen = AppearanceManager::instance()->pen("pen.endpoint", m_selectionColor);
    endpointPen.setCosmetic(true);
    painter.setPen(endpointPen);
    painter.setBrush(AppearanceManager::instance()->color("viewport.handle"));
    painter.drawEllipse(QPointF(line->x0, line->y0), radius, radius);
    painter.drawEllipse(QPointF(line->x1, line->y1), radius, radius);

    painter.restore();
}

void ViewportPanel::drawGrid(QPainter &painter, int canvasW, int canvasH, double totalScale)
{
    Q_UNUSED(totalScale);
    const int step = qMax(1, ProjectManager::instance()->gridStep());

    QPen gridPen = AppearanceManager::instance()->pen("pen.thin", ProjectManager::instance()->gridColor());
    gridPen.setCosmetic(true);
    painter.save();
    painter.setPen(gridPen);
    for (int x = step; x < canvasW; x += step)
        painter.drawLine(QPointF(x, 0), QPointF(x, canvasH));
    for (int y = step; y < canvasH; y += step)
        painter.drawLine(QPointF(0, y), QPointF(canvasW, y));
    painter.restore();
}

void ViewportPanel::drawSnapGuides(QPainter &painter, int canvasW, int canvasH)
{
    if (m_activeSnapGuides.isEmpty())
        return;

    auto *project = ProjectManager::instance();
    painter.save();
    for (const SnapGuide &guide : m_activeSnapGuides) {
        QColor color;
        switch (guide.kind) {
        case SnapGuideKind::Canvas:
            color = project->snapCanvasGuideColor();
            break;
        case SnapGuideKind::Grid:
            color = project->snapGridGuideColor();
            break;
        case SnapGuideKind::Object:
            color = project->snapObjectGuideColor();
            break;
        }

        QPen pen = AppearanceManager::instance()->pen("pen.selection", color);
        pen.setCosmetic(true);
        painter.setPen(pen);
        if (guide.orientation == Qt::Vertical)
            painter.drawLine(QPointF(guide.position, 0), QPointF(guide.position, canvasH));
        else
            painter.drawLine(QPointF(0, guide.position), QPointF(canvasW, guide.position));
    }
    painter.restore();
}

QList<int> ViewportPanel::movableSelection() const
{
    QList<int> indexes;
    for (int index : m_selectedIndexes) {
        const auto object = ProjectManager::instance()->getObjectAt(index);
        if (object && object->canMove()) indexes.append(index);
    }
    return indexes;
}

void ViewportPanel::drawSymmetryAxes(QPainter &painter, int canvasW, int canvasH)
{
    auto *project = ProjectManager::instance();
    painter.save();
    const double half = 4.0 / currentTotalScale();
    for (const auto &axis : project->symmetryAxes()) {
        bool visible = false;
        for (const auto &object : project->getObjects()) {
            const auto *copy = dynamic_cast<SymmetryCopyObject *>(object.data());
            if (copy && copy->axis() == axis && project->isObjectOnVisibleLayer(copy)) { visible = true; break; }
        }
        if (!visible) continue;
        QColor color = project->snapObjectGuideColor();
        QPen pen = AppearanceManager::instance()->pen(m_dragMode == SymmetryAxisMove && m_dragAxisId == axis->id ? "pen.symmetryActive" : "pen.symmetry", color);
        pen.setCosmetic(true); painter.setPen(pen); painter.setBrush(palette().color(QPalette::Window));
        const bool vertical = axis->orientation == Qt::Vertical;
        if (vertical) painter.drawLine(QPointF(axis->position, 0), QPointF(axis->position, canvasH));
        else painter.drawLine(QPointF(0, axis->position), QPointF(canvasW, axis->position));
        const QPointF center = vertical ? QPointF(axis->position, canvasH / 2.0) : QPointF(canvasW / 2.0, axis->position);
        painter.drawRect(QRectF(center.x() - half, center.y() - half, half * 2, half * 2));
    }
    painter.restore();
}

int ViewportPanel::hitTestSymmetryAxis(const QPointF &canvasPos) const
{
    auto *project = ProjectManager::instance();
    if (!QRectF(0, 0, project->getCanvasWidth(), project->getCanvasHeight()).contains(canvasPos)) return -1;
    double distance = 6.0 / currentTotalScale();
    int id = -1;
    for (const auto &object : project->getObjects()) {
        const auto *copy = dynamic_cast<SymmetryCopyObject *>(object.data());
        if (!copy || !project->isObjectOnVisibleLayer(copy)) continue;
        const auto &axis = copy->axis();
        const double d = qAbs((axis->orientation == Qt::Vertical ? canvasPos.x() : canvasPos.y()) - axis->position);
        if (d <= distance) { distance = d; id = axis->id; }
    }
    return id;
}

QRectF visibleBoundsForIndexes(const QList<int> &indexes)
{
    QRectF bounds;
    bool hasBounds = false;
    auto *project = ProjectManager::instance();

    for (int index : indexes) {
        const auto object = project->getObjectAt(index);
        if (!object || !ProjectManager::instance()->isObjectVisibleInEditor(object.data()))
            continue;
        bounds = hasBounds ? bounds.united(object->getBoundingRect()) : object->getBoundingRect();
        hasBounds = true;
    }

    return hasBounds ? bounds : QRectF();
}

QList<QRectF> snapTargetRectsForSelection(const QSet<int> &selectedSet)
{
    QList<QRectF> targets;
    QSet<int> groupedMembers;
    auto *project = ProjectManager::instance();

    for (const auto &group : project->objectGroups()) {
        bool intersectsSelection = false;
        for (int member : group.members) {
            groupedMembers.insert(member);
            if (selectedSet.contains(member))
                intersectsSelection = true;
        }

        if (intersectsSelection)
            continue;

        const QRectF bounds = visibleBoundsForIndexes(group.members);
        if (!bounds.isEmpty())
            targets.append(bounds);
    }

    for (int i = 0; i < project->getObjectCount(); ++i) {
        if (selectedSet.contains(i) || groupedMembers.contains(i))
            continue;

        const auto object = project->getObjectAt(i);
        if (!object || !ProjectManager::instance()->isObjectVisibleInEditor(object.data()))
            continue;
        if (const auto *copy = dynamic_cast<SymmetryCopyObject *>(object.data()); copy && selectedSet.contains(project->getObjects().indexOf(copy->source()))) continue;

        const QRectF bounds = object->getBoundingRect();
        if (!bounds.isEmpty())
            targets.append(bounds);
    }

    return targets;
}

ViewportPanel::SnapResult ViewportPanel::snappedMoveDeltaForSelection(
    const QList<int> &objectIndexes, const QRectF &originalRect, const QPointF &delta,
    Qt::KeyboardModifiers modifiers) const
{
    auto *project = ProjectManager::instance();
    ObjectSnapper::Options options;
    options.canvas = QSizeF(project->getCanvasWidth(), project->getCanvasHeight());
    options.tolerance = 8.0 / currentTotalScale();
    options.gridStep = project->gridStep();
    const bool enabled = !modifiers.testFlag(Qt::AltModifier);
    options.canvasEnabled = enabled && project->snapToCanvas();
    options.gridEnabled = enabled && project->snapToGrid();
    options.objectsEnabled = enabled && project->snapToObjects();
    if (modifiers.testFlag(Qt::ShiftModifier)) {
        // Ограничиваем и перемещение, и привязки: другая ось не должна дрейфовать.
        options.horizontalEnabled = qAbs(delta.x()) >= qAbs(delta.y());
        options.verticalEnabled = !options.horizontalEnabled;
    }
    const QSet<int> selectedSet(m_selectedIndexes.begin(), m_selectedIndexes.end());
    const auto targets = options.objectsEnabled ? snapTargetRectsForSelection(selectedSet) : QList<QRectF>{};
    auto result = ObjectSnapper::snapMove(originalRect, delta, targets, options);
    QRectF constraintRect;
    for (int index : objectIndexes) {
        const auto object = project->getObjectAt(index);
        if (!object) continue;
        const auto bounds = object->canvasConstraintRect().translated(-m_dragLastAppliedDelta);
        constraintRect = constraintRect.isNull() ? bounds : constraintRect.united(bounds);
    }
    result.delta = CanvasGeometry::constrainMove(constraintRect, result.delta,
        project->getCanvasWidth(), project->getCanvasHeight());
    result.delta = m_dragLastAppliedDelta + project->constrainSymmetryMove(
        objectIndexes, result.delta - m_dragLastAppliedDelta);
    ObjectSnapper::validateGuides(result, originalRect.translated(result.delta), targets, options);
    return result;
}

ViewportPanel::SnapPointResult ViewportPanel::snappedPoint(const QList<int> &excludedIndexes, const QPointF &point) const
{
    auto *project = ProjectManager::instance();
    SnapPointResult result;
    result.point = point;
    const double snapDistance = qMax(1.0, 8.0 / currentTotalScale());

    QSet<int> excludedSet;
    for (int index : excludedIndexes)
        excludedSet.insert(index);

    auto applyX = [&result](double target, SnapGuideKind kind) {
        result.point.setX(target);
        result.guides.append({kind, Qt::Vertical, target});
    };
    auto applyY = [&result](double target, SnapGuideKind kind) {
        result.point.setY(target);
        result.guides.append({kind, Qt::Horizontal, target});
    };

    if (project->snapToGrid()) {
        const double gridStep = qMax(1, project->gridStep());
        const double targetX = qRound(result.point.x() / gridStep) * gridStep;
        const double targetY = qRound(result.point.y() / gridStep) * gridStep;
        applyX(targetX, SnapGuideKind::Grid);
        applyY(targetY, SnapGuideKind::Grid);
    }

    if (project->snapToCanvas()) {
        const QVector<double> canvasX = {0.0, project->getCanvasWidth() / 2.0, static_cast<double>(project->getCanvasWidth())};
        const QVector<double> canvasY = {0.0, project->getCanvasHeight() / 2.0, static_cast<double>(project->getCanvasHeight())};
        for (double x : canvasX) {
            if (qAbs(result.point.x() - x) <= snapDistance) {
                applyX(x, SnapGuideKind::Canvas);
                break;
            }
        }
        for (double y : canvasY) {
            if (qAbs(result.point.y() - y) <= snapDistance) {
                applyY(y, SnapGuideKind::Canvas);
                break;
            }
        }
    }

    if (project->snapToObjects()) {
        const QList<QRectF> targetRects = snapTargetRectsForSelection(excludedSet);
        double bestDistanceX = snapDistance + 1.0;
        double bestTargetX = result.point.x();
        double bestDistanceY = snapDistance + 1.0;
        double bestTargetY = result.point.y();

        for (const QRectF &rect : targetRects) {
            const QVector<QPointF> anchors = {
                rect.topLeft(),
                rect.topRight(),
                rect.bottomLeft(),
                rect.bottomRight(),
                rect.center(),
                QPointF(rect.center().x(), rect.top()),
                QPointF(rect.center().x(), rect.bottom()),
                QPointF(rect.left(), rect.center().y()),
                QPointF(rect.right(), rect.center().y())
            };

            for (const QPointF &anchor : anchors) {
                const double dx = qAbs(result.point.x() - anchor.x());
                if (dx <= snapDistance && dx < bestDistanceX) {
                    bestDistanceX = dx;
                    bestTargetX = anchor.x();
                }

                const double dy = qAbs(result.point.y() - anchor.y());
                if (dy <= snapDistance && dy < bestDistanceY) {
                    bestDistanceY = dy;
                    bestTargetY = anchor.y();
                }
            }
        }

        if (bestDistanceX <= snapDistance)
            applyX(bestTargetX, SnapGuideKind::Object);
        if (bestDistanceY <= snapDistance)
            applyY(bestTargetY, SnapGuideKind::Object);
    }

    result.point = clampedPointToCanvas(result.point, project->getCanvasWidth(), project->getCanvasHeight());
    return result;
}

ViewportPanel::SnapResizeResult ViewportPanel::snappedResizeDelta(int objectIndex, const QRectF &bounds, int edgeFlags, const QPointF &delta) const
{
    auto *project = ProjectManager::instance();
    SnapResizeResult result;
    result.delta = delta;
    const double snapDistance = qMax(1.0, 8.0 / currentTotalScale());
    const double gridStep = qMax(1, project->gridStep());
    QSet<int> excludedSet;
    excludedSet.insert(objectIndex);

    auto applyX = [&result](double target, double source, SnapGuideKind kind) {
        result.delta.setX(result.delta.x() + target - source);
        result.guides.append({kind, Qt::Vertical, target});
    };
    auto applyY = [&result](double target, double source, SnapGuideKind kind) {
        result.delta.setY(result.delta.y() + target - source);
        result.guides.append({kind, Qt::Horizontal, target});
    };
    auto movingX = [edgeFlags]() {
        return edgeFlags & (1 | 2);
    };
    auto movingY = [edgeFlags]() {
        return edgeFlags & (4 | 8);
    };
    auto sourceX = [&bounds, edgeFlags, &result]() {
        return (edgeFlags & 1) ? bounds.left() + result.delta.x()
                               : bounds.right() + result.delta.x();
    };
    auto sourceY = [&bounds, edgeFlags, &result]() {
        return (edgeFlags & 4) ? bounds.top() + result.delta.y()
                               : bounds.bottom() + result.delta.y();
    };

    if (project->snapToGrid()) {
        if (movingX()) {
            const double source = sourceX();
            applyX(qRound(source / gridStep) * gridStep, source, SnapGuideKind::Grid);
        }
        if (movingY()) {
            const double source = sourceY();
            applyY(qRound(source / gridStep) * gridStep, source, SnapGuideKind::Grid);
        }
    }

    if (project->snapToCanvas()) {
        if (movingX()) {
            const double source = sourceX();
            const QVector<double> targets = {0.0, project->getCanvasWidth() / 2.0, static_cast<double>(project->getCanvasWidth())};
            for (double target : targets) {
                if (qAbs(source - target) <= snapDistance) {
                    applyX(target, source, SnapGuideKind::Canvas);
                    break;
                }
            }
        }
        if (movingY()) {
            const double source = sourceY();
            const QVector<double> targets = {0.0, project->getCanvasHeight() / 2.0, static_cast<double>(project->getCanvasHeight())};
            for (double target : targets) {
                if (qAbs(source - target) <= snapDistance) {
                    applyY(target, source, SnapGuideKind::Canvas);
                    break;
                }
            }
        }
    }

    if (project->snapToObjects()) {
        const QList<QRectF> targetRects = snapTargetRectsForSelection(excludedSet);
        if (movingX()) {
            const double source = sourceX();
            double bestDistance = snapDistance + 1.0;
            double bestTarget = source;
            for (const QRectF &rect : targetRects) {
                const QVector<double> targets = {rect.left(), rect.center().x(), rect.right()};
                for (double target : targets) {
                    const double distance = qAbs(source - target);
                    if (distance <= snapDistance && distance < bestDistance) {
                        bestDistance = distance;
                        bestTarget = target;
                    }
                }
            }
            if (bestDistance <= snapDistance)
                applyX(bestTarget, source, SnapGuideKind::Object);
        }

        if (movingY()) {
            const double source = sourceY();
            double bestDistance = snapDistance + 1.0;
            double bestTarget = source;
            for (const QRectF &rect : targetRects) {
                const QVector<double> targets = {rect.top(), rect.center().y(), rect.bottom()};
                for (double target : targets) {
                    const double distance = qAbs(source - target);
                    if (distance <= snapDistance && distance < bestDistance) {
                        bestDistance = distance;
                        bestTarget = target;
                    }
                }
            }
            if (bestDistance <= snapDistance)
                applyY(bestTarget, source, SnapGuideKind::Object);
        }
    }

    result.delta = constrainedResizeDeltaToCanvas(
        bounds,
        edgeFlags,
        result.delta,
        project->getCanvasWidth(),
        project->getCanvasHeight()
    );
    return result;
}

QRectF ViewportPanel::selectedObjectsRect() const
{
    QRectF bounds;
    bool hasBounds = false;
    auto *project = ProjectManager::instance();

    for (int index : m_selectedIndexes) {
        const auto object = project->getObjectAt(index);
        if (!object || !ProjectManager::instance()->isObjectVisibleInEditor(object.data()))
            continue;

        if (!hasBounds) {
            bounds = object->getBoundingRect();
            hasBounds = true;
        } else {
            bounds = bounds.united(object->getBoundingRect());
        }
    }

    return hasBounds ? bounds : QRectF();
}

bool ViewportPanel::selectedObjectContains(const QPointF &canvasPos) const
{
    auto *project = ProjectManager::instance();
    for (int i = m_selectedIndexes.size() - 1; i >= 0; --i) {
        const auto object = project->getObjectAt(m_selectedIndexes[i]);
        if (object && ProjectManager::instance()->isObjectVisibleInEditor(object.data()) && object->contains(canvasPos))
            return true;
    }
    return false;
}

void ViewportPanel::beginMoveDrag(const QPointF &canvasPos, const QRectF &bounds)
{
    Q_UNUSED(bounds);
    const auto movable = movableSelection();
    if (movable.isEmpty()) { m_dragMode = None; return; }
    m_dragMode = Move;
    m_dragStartCanvasPos = canvasPos;
    m_dragPointerCanvasPos = canvasPos;
    m_dragStartBounds = QRectF();
    for (int index : movable) {
        const auto rect = ProjectManager::instance()->getObjectAt(index)->getBoundingRect();
        m_dragStartBounds = m_dragStartBounds.isNull() ? rect : m_dragStartBounds.united(rect);
    }
    m_dragLastAppliedDelta = QPointF(0.0, 0.0);
    m_dragStartObjectBounds.clear();
    clearSnapGuides();

    auto *project = ProjectManager::instance();
    const QList<int> dragIndexes = m_selectedIndexes.isEmpty() && m_selectedIndex >= 0
        ? QList<int>{m_selectedIndex}
        : m_selectedIndexes;

    for (int index : dragIndexes) {
        const auto object = project->getObjectAt(index);
        if (object && object->canMove())
            m_dragStartObjectBounds.insert(index, object->getBoundingRect());
    }
}

void ViewportPanel::moveObjectToDragDelta(int index, const QPointF &delta)
{
    const auto object = ProjectManager::instance()->getObjectAt(index);
    if (!object || !object->canMove() || !m_dragStartObjectBounds.contains(index))
        return;

    const QRectF startRect = m_dragStartObjectBounds.value(index);
    const QPointF targetTopLeft = startRect.topLeft() + delta;
    const QPointF correction = targetTopLeft - object->getBoundingRect().topLeft();

    if (!qFuzzyIsNull(correction.x()) || !qFuzzyIsNull(correction.y()))
        object->moveBy(correction.x(), correction.y());
}

void ViewportPanel::clearSnapGuides()
{
    m_activeSnapGuides.clear();
    m_activeSpacingGuides.clear();
}

void ViewportPanel::updateMoveDrag(Qt::KeyboardModifiers modifiers)
{
    if (m_dragDuplicatePending) return;
    if (m_dragDuplicating) modifiers &= ~Qt::AltModifier;
    const auto movable = movableSelection();
    if (movable.isEmpty()) return;
    const auto snap = snappedMoveDeltaForSelection(movable, m_dragStartBounds,
        m_dragPointerCanvasPos - m_dragStartCanvasPos, modifiers);
    m_activeSnapGuides = snap.guides;
    m_activeSpacingGuides = snap.spacingGuides;
    const QPointF applied = snap.delta - m_dragLastAppliedDelta;
    if (!qFuzzyIsNull(applied.x()) || !qFuzzyIsNull(applied.y())) {
        ensureDragHistoryRecorded();
        for (int index : movable) moveObjectToDragDelta(index, snap.delta);
        m_dragLastAppliedDelta = snap.delta;
        emit objectChanged();
    }
    update();
}

void ViewportPanel::ensureDragHistoryRecorded()
{
    if (m_dragHistoryRecorded)
        return;

    ProjectManager::instance()->recordObjectEdit();
    m_dragHistoryRecorded = true;
    m_dragEditedObjects = true;
}

int ViewportPanel::hitTestManipulators(const QPointF &pos, const QPolygonF &polygon, bool canResize, bool canRotate) const
{
    if (polygon.size() < 4) return 0;
    const double baseSize = handleSizeInCanvas();
    const double size = baseSize * 1.5; // Чуть больше зона клика
    const double half = size / 2.0;

    auto isHit = [pos, half](double x, double y) {
        return qAbs(pos.x() - x) <= half && qAbs(pos.y() - y) <= half;
    };

    const auto handle = rotationHandle(polygon, baseSize * 3);
    if (canRotate && isHit(handle.x(), handle.y())) return 100;

    if (!canResize)
        return 0;

    const auto handles = selectionHandles(polygon);
    const int flags[] = {1 | 4, 4, 2 | 4, 2, 2 | 8, 8, 1 | 8, 1};
    for (int i = 0; i < handles.size(); ++i)
        if (isHit(handles[i].x(), handles[i].y())) return flags[i];

    return 0; // Нет попадания
}

int ViewportPanel::hitTestDashedLineEndpoints(const QPointF &canvasPos, const DashedLineObject *line) const
{
    if (!line)
        return -1;

    const double radius = handleSizeInCanvas() * 1.25;
    const QPointF start(line->x0, line->y0);
    const QPointF end(line->x1, line->y1);

    if (QLineF(canvasPos, start).length() <= radius)
        return 0;
    if (QLineF(canvasPos, end).length() <= radius)
        return 1;

    return -1;
}

void ViewportPanel::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    auto pm = ProjectManager::instance();

    // заливаем фон виджета цветом, заданным для #ViewportPanel в QSS
    painter.fillRect(rect(), palette().color(QPalette::Window));

    int canvasW = pm->getCanvasWidth();
    int canvasH = pm->getCanvasHeight();

    // вычисляем масштаб для вписывания холста в окно
    double scaleX = static_cast<double>(width()) / canvasW;
    double scaleY = static_cast<double>(height()) / canvasH;
    double fitScale = qMin(scaleX, scaleY) * 0.95;

    double totalScale = fitScale * m_scale;

    // центрируем холст
    double offsetX = (width() - canvasW * totalScale) / 2.0 + m_offsetX;
    double offsetY = (height() - canvasH * totalScale) / 2.0 + m_offsetY;

    painter.save();
    painter.translate(offsetX, offsetY);
    painter.scale(totalScale, totalScale);

    // рисуем холст
    painter.fillRect(0, 0, canvasW, canvasH, pm->getBackgroundColor());

    // рисуем все объекты
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    const auto &objects = pm->getObjects();
    for (int i = objects.size() - 1; i >= 0; --i) {
        if (!ProjectManager::instance()->isObjectVisibleInEditor(objects[i].data()))
            continue;

        painter.save();
        objects[i]->draw(painter);
        painter.restore();
    }

    // Сетка — редакторский слой поверх всей сцены; ручки остаются над сеткой.
    if (pm->showGrid())
        drawGrid(painter, canvasW, canvasH, totalScale);
    drawSymmetryAxes(painter, canvasW, canvasH);

    for (int i = objects.size() - 1; i >= 0; --i) {
        if (!pm->isObjectVisibleInEditor(objects[i].data())) continue;
        // Рисуем выделение
        if (m_selectedIndexes.contains(i)) {
            m_selectionColor = pm->editorLayerColor(objects[i]->editorLayerId());
            const bool singleSelection = m_selectedIndexes.size() == 1;
            if (singleSelection) {
                if (auto dashedLine = dynamic_cast<DashedLineObject*>(objects[i].data())) {
                    drawDashedLineEndpointManipulators(painter, dashedLine);
                    continue;
                }
            }

            bool canRotate = objects[i]->supportsRotationHandle();
            drawManipulators(painter, objects[i]->selectionPolygon(), singleSelection && objects[i]->canResize(), singleSelection && canRotate);
            if (singleSelection && canRotate) drawRotationPivot(painter, objects[i].data());
        }
    }

    if (m_selectedIndexes.size() > 1) {
        const int layer = objects[m_selectedIndexes.first()]->editorLayerId();
        const bool sameLayer = std::all_of(m_selectedIndexes.cbegin(), m_selectedIndexes.cend(), [&objects, layer](int index) {
            return objects[index]->editorLayerId() == layer;
        });
        const QRectF groupRect = selectedObjectsRect();
        if (sameLayer && !groupRect.isNull()) {
            m_selectionColor = pm->editorLayerColor(layer);
            drawManipulators(painter, QPolygonF(groupRect), false, false);
        }
    }

    drawSnapGuides(painter, canvasW, canvasH);
    SpacingGuidePainter::draw(painter, m_activeSpacingGuides,
        pm->snapObjectGuideColor(), palette().color(QPalette::Window));

    // Рисуем рамку выделения
    if (m_dragMode == MarqueeSelect) {
        painter.save();
        const QColor marqueeColor = AppearanceManager::instance()->color("viewport.marquee");
        painter.setBrush(marqueeColor);
        painter.setPen(AppearanceManager::instance()->pen("pen.selection", palette().color(QPalette::Highlight)));
        QRectF marqueeRect(m_marqueeStartPos, m_marqueeCurrentPos);
        painter.drawRect(marqueeRect.normalized());
        painter.restore();
    }

    painter.restore();

    // рисуем рамку вокруг холста
    const QColor canvasFrameColor = AppearanceManager::instance()->color("viewport.frame");
    painter.setPen(AppearanceManager::instance()->pen("pen.thin", canvasFrameColor));
    painter.drawRect(QRectF(offsetX, offsetY, canvasW * totalScale, canvasH * totalScale));
}

void ViewportPanel::wheelEvent(QWheelEvent *event)
{
    resetObjectPick();
    // масштабирование при зажатом Ctrl
    if (event->modifiers() & Qt::ControlModifier) {
        const double zoomStep = 0.1;
        if (event->angleDelta().y() > 0) {
            m_scale = qMin(m_scale * (1.0 + zoomStep), 10.0);
        } else {
            m_scale = qMax(m_scale * (1.0 - zoomStep), 0.1);
        }
        storeViewState();
        update();
        event->accept();
    } else {
        event->ignore();
    }
}

QList<int> ViewportPanel::objectsAt(const QPointF &position) const
{
    auto *project = ProjectManager::instance();
    QList<int> hits;
    QSet<int> seen;
    for (int i = 0; i < project->getObjectCount(); ++i) {
        const auto object = project->getObjectAt(i);
        if (seen.contains(i) || !project->isObjectVisibleInEditor(object.data())
            || object->isSelectionLocked() || !object->contains(position)) continue;
        hits.append(i);
        for (int member : project->groupMembersForObject(i)) seen.insert(member);
    }
    return hits;
}

void ViewportPanel::selectHitObject(int index)
{
    auto *project = ProjectManager::instance();
    const auto object = project->getObjectAt(index);
    if (!object || object->isSelectionLocked() || !project->isObjectVisibleInEditor(object.data())) return;
    auto members = project->groupMembersForObject(index);
    if (members.isEmpty()) members.append(index);
    setSelectedIndexes(members);
    emit objectSelected(m_selectedIndex);
    emit selectionChanged(m_selectedIndexes);
    update();
}

void ViewportPanel::prepareObjectPick(const QPoint &position)
{
    m_pickCandidates = objectsAt(mapToCanvas(position));
    m_pickPending = m_pickCandidates.size() > 1;
    if (!m_pickPending) { m_cycleCandidates.clear(); return; }
    const bool repeated = QLineF(position, m_cyclePosition).length() < 5
        && m_pickCandidates == m_cycleCandidates && m_selectedIndexes == m_cycleSelection;
    m_nextPick = m_pickCandidates.first();
    if (repeated) {
        for (int i = 0; i < m_pickCandidates.size(); ++i)
            if (m_cycleSelection.contains(m_pickCandidates[i])) {
                m_nextPick = m_pickCandidates[(i + 1) % m_pickCandidates.size()]; break;
            }
    }
    m_pickPressPosition = position;
    m_objectPickTimer.start(qMax(400, QApplication::startDragTime()));
}

void ViewportPanel::showObjectPicker()
{
    if (!m_pickPending || !isVisible()) return;
    m_pickPending = false;
    m_suppressPickRelease = true;
    m_dragMode = None;
    auto *menu = new QMenu(this);
    menu->setObjectName("ViewportObjectPicker");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    m_objectPickMenu = menu;
    menu->addSection(tr("Объекты под курсором"));
    auto *project = ProjectManager::instance();
    for (int index : m_pickCandidates) {
        const auto object = project->getObjectAt(index);
        if (!object) continue;
        auto name = object->customName().isEmpty() ? object->getDisplayName() : object->customName();
        name.replace('&', "&&"); // QMenu не должен превращать имя объекта в мнемонику.
        auto *action = menu->addAction(name);
        action->setCheckable(true);
        action->setChecked(m_selectedIndexes.contains(index));
        connect(action, &QAction::triggered, this, [this, object] {
            selectHitObject(ProjectManager::instance()->getObjects().indexOf(object));
            m_cycleCandidates.clear();
        });
    }
    menu->popup(mapToGlobal(m_pickPressPosition) + QPoint(8, 8));
}

void ViewportPanel::resetObjectPick()
{
    m_objectPickTimer.stop();
    m_pickPending = false;
    m_cycleCandidates.clear();
    m_cycleSelection.clear();
    if (m_objectPickMenu) m_objectPickMenu->close();
}

void ViewportPanel::focusOutEvent(QFocusEvent *event)
{
    m_objectPickTimer.stop();
    m_pickPending = false;
    BasePanel::focusOutEvent(event);
}

void ViewportPanel::mousePressEvent(QMouseEvent *event)
{
    m_objectPickTimer.stop();
    m_pickPending = false;
    m_suppressPickRelease = false;
    setFocus(Qt::MouseFocusReason);
    m_dragHistoryRecorded = false;
    m_dragEditedObjects = false;
    m_dragDuplicatePending = m_dragDuplicating = false;
    m_dragOriginalSelection = m_selectedIndexes;

    if (event->button() == Qt::LeftButton) {
        QPointF canvasPos = mapToCanvas(event->pos());
        m_lastMousePos = canvasPos;
        auto pm = ProjectManager::instance();
        m_dragDuplicatePending = event->modifiers().testFlag(Qt::AltModifier)
            && !(event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier))
            && !m_selectedIndexes.isEmpty() && selectedObjectContains(canvasPos);
        if (event->modifiers() == EditorGestures::rotationPivotModifiers) {
            m_dragMode = None;
            if (m_selectedIndex >= 0 && pm->setObjectRotationPivot(m_selectedIndex, canvasPos)) {
                emit objectChanged(); update();
            }
            event->accept(); return;
        }
        if (event->modifiers() == Qt::NoModifier) {
            const int axisId = hitTestSymmetryAxis(canvasPos);
            if (axisId >= 0) {
                for (const auto &axis : pm->symmetryAxes()) if (axis->id == axisId) m_dragAxisStartPosition = axis->position;
                m_dragAxisId = axisId; m_dragMode = SymmetryAxisMove; m_dragStartCanvasPos = canvasPos;
                event->accept(); return;
            }
        }

        // Модификаторы манипуляторов проверяются до добавления к выделению:
        // Shift/Ctrl на ручке меняют преобразование, а на объекте — выделение.
        if (m_selectedIndex >= 0 && m_selectedIndex < pm->getObjectCount()) {
            const auto object = pm->getObjectAt(m_selectedIndex);
            if (ProjectManager::instance()->isObjectVisibleInEditor(object.data()) && !object->isSelectionLocked()) {
                if (const auto *line = dynamic_cast<const DashedLineObject *>(object.data())) {
                    const int endpoint = hitTestDashedLineEndpoints(canvasPos, line);
                    if (endpoint >= 0) {
                        m_dragMode = LineEndpoint;
                        m_lineEndpointIndex = endpoint;
                        m_dragStartCanvasPos = canvasPos;
                        return;
                    }
                }
                const int handle = hitTestManipulators(canvasPos, object->selectionPolygon(), object->canResize(), object->supportsRotationHandle());
                if (handle == 100) {
                    m_dragMode = Rotate;
                    m_rotationCenter = object->rotationCenter();
                    // При совпадении ручки с центром направление поворота не определено.
                    if (QLineF(canvasPos, m_rotationCenter).length() < 1e-9) { m_dragMode = None; return; }
                    if (const auto *rotation = dynamic_cast<const RotationObject *>(object.data())) m_rotationStartAngle = rotation->getAngleDegrees();
                    else if (const auto *image = dynamic_cast<const ImageObject *>(object.data())) m_rotationStartAngle = image->rotationDegrees;
                    else if (const auto *pitch = dynamic_cast<const PitchScaleObject *>(object.data())) m_rotationStartAngle = pitch->rotationAngle;
                    else if (const auto *bank = dynamic_cast<const BankScaleObject *>(object.data())) m_rotationStartAngle = bank->bankAngle;
                    m_rotationStartPointerAngle = qRadiansToDegrees(qAtan2(canvasPos.y() - m_rotationCenter.y(), canvasPos.x() - m_rotationCenter.x()));
                    return;
                }
                if (handle > 0) {
                    m_dragMode = Resize;
                    m_resizeEdgeFlags = handle;
                    return;
                }
            }
        }

        if (event->modifiers() == Qt::NoModifier) prepareObjectPick(event->pos());
        else m_cycleCandidates.clear();
        const bool additive = !m_dragDuplicatePending && (event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::MetaModifier));
        m_marqueeBaseSelection = additive ? m_selectedIndexes : QList<int>{};
        if (additive) {
            m_dragMode = None;
            int hit = -1;
            for (int i = 0; i < pm->getObjectCount(); ++i) {
                const auto object = pm->getObjectAt(i);
                if (ProjectManager::instance()->isObjectVisibleInEditor(object.data()) && !object->isSelectionLocked() && object->contains(canvasPos)) {
                    hit = i;
                    break;
                }
            }
            if (hit >= 0) {
                auto members = pm->groupMembersForObject(hit);
                if (members.isEmpty()) members.append(hit);
                QList<int> next = m_selectedIndexes;
                const bool toggle = event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier);
                const bool allSelected = std::all_of(members.begin(), members.end(), [&](int index) {
                    const auto object = pm->getObjectAt(index);
                    return !object || object->isSelectionLocked() || !ProjectManager::instance()->isObjectVisibleInEditor(object.data()) || next.contains(index);
                });
                for (int index : members) {
                    if (toggle && allSelected) next.removeAll(index);
                    else if (!next.contains(index)) next.append(index);
                }
                std::sort(next.begin(), next.end());
                setSelectedIndexes(next);
                emit objectSelected(m_selectedIndex);
                emit selectionChanged(m_selectedIndexes);
            } else {
                m_dragMode = MarqueeSelect;
                m_marqueeStartPos = canvasPos;
                m_marqueeCurrentPos = canvasPos;
            }
            update();
            return;
        }

        if (m_selectedIndexes.size() > 1 && selectedObjectContains(canvasPos)) {
            beginMoveDrag(canvasPos, selectedObjectsRect());
            return;
        }

        // 1. Проверяем клик по манипуляторам выделенного объекта
        if (m_selectedIndex >= 0 && m_selectedIndex < pm->getObjectCount()) {
            auto obj = pm->getObjectAt(m_selectedIndex);
            if (!ProjectManager::instance()->isObjectVisibleInEditor(obj.data())) {
                setSelectedIndex(-1);
                emit objectSelected(-1);
                emit selectionChanged({});
                return;
            }
            if (auto dashedLine = dynamic_cast<DashedLineObject*>(obj.data())) {
                const int endpoint = hitTestDashedLineEndpoints(canvasPos, dashedLine);
                if (endpoint >= 0) {
                    m_dragMode = LineEndpoint;
                    m_lineEndpointIndex = endpoint;
                    m_dragStartCanvasPos = canvasPos;
                    return;
                }
            }


            if (obj->contains(canvasPos)) {
                beginMoveDrag(canvasPos, obj->getBoundingRect());
                return;
            }
        }

        // 2. Ищем объект под курсором (верхние строки списка считаются верхними слоями)
        m_dragMode = None;
        int newSelection = -1;
        for (int i = 0; i < pm->getObjectCount(); ++i) {
            auto candidate = pm->getObjectAt(i);
            if (ProjectManager::instance()->isObjectVisibleInEditor(candidate.data()) && !candidate->isSelectionLocked() && candidate->contains(canvasPos)) {
                newSelection = i;
                break;
            }
        }

        QList<int> newSelectionIndexes;
        if (newSelection >= 0) {
            const QList<int> groupMembers = pm->groupMembersForObject(newSelection);
            newSelectionIndexes = groupMembers.isEmpty() ? QList<int>{newSelection} : groupMembers;
        }

        if (m_selectedIndexes != newSelectionIndexes) {
            setSelectedIndexes(newSelectionIndexes);
            emit objectSelected(m_selectedIndex);
            emit selectionChanged(m_selectedIndexes);
        }

        if (newSelection >= 0) {
            if (m_selectedIndexes.size() > 1) {
                beginMoveDrag(canvasPos, selectedObjectsRect());
                return;
            }

            auto selected = pm->getObjectAt(newSelection);
            if (selected) {
                if (auto dashedLine = dynamic_cast<DashedLineObject*>(selected.data())) {
                    const int endpoint = hitTestDashedLineEndpoints(canvasPos, dashedLine);
                    if (endpoint >= 0) {
                        m_dragMode = LineEndpoint;
                        m_lineEndpointIndex = endpoint;
                        m_dragStartCanvasPos = canvasPos;
                    } else {
                        beginMoveDrag(canvasPos, selected->getBoundingRect());
                    }
                } else {
                    beginMoveDrag(canvasPos, selected->getBoundingRect());
                }
            }
        }

        if (m_dragMode == None) {
            m_dragMode = MarqueeSelect;
            m_marqueeStartPos = canvasPos;
            m_marqueeCurrentPos = canvasPos;
        }
    } else if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton) {
        resetObjectPick();
        m_dragMode = Pan;
        m_lastMousePos = event->pos(); // Для пана используем экранные координаты
    }
}

void ViewportPanel::mouseMoveEvent(QMouseEvent *event)
{
    if (m_pickPending) {
        if ((event->pos() - m_pickPressPosition).manhattanLength() < QApplication::startDragDistance()) return;
        resetObjectPick();
    }
    if (m_dragMode == SymmetryAxisMove) {
        const auto position = mapToCanvas(event->pos());
        auto *project = ProjectManager::instance();
        for (const auto &axis : project->symmetryAxes()) if (axis->id == m_dragAxisId) {
            const double delta = axis->orientation == Qt::Vertical ? position.x() - m_dragStartCanvasPos.x() : position.y() - m_dragStartCanvasPos.y();
            if (project->setSymmetryAxisPosition(m_dragAxisId, m_dragAxisStartPosition + delta, !m_dragHistoryRecorded)) {
                m_dragHistoryRecorded = m_dragEditedObjects = true;
                emit objectChanged();
            }
            update(); event->accept(); return;
        }
        m_dragMode = None;
    }
    if (m_dragMode == None) {
        const int axisId = hitTestSymmetryAxis(mapToCanvas(event->pos()));
        if (axisId >= 0) {
            for (const auto &axis : ProjectManager::instance()->symmetryAxes()) if (axis->id == axisId)
                setCursor(axis->orientation == Qt::Vertical ? Qt::SizeHorCursor : Qt::SizeVerCursor);
        } else unsetCursor();
        return;
    }

    if (m_dragMode == Pan) {
        QPoint delta = event->pos() - m_lastMousePos.toPoint();
        m_offsetX += delta.x();
        m_offsetY += delta.y();
        m_lastMousePos = event->pos();
        storeViewState();
        update();
        return;
    }

    if (m_dragMode == MarqueeSelect) {
        m_marqueeCurrentPos = mapToCanvas(event->pos());
        update();
        return;
    }

    QPointF canvasPos = mapToCanvas(event->pos());
    double dx = canvasPos.x() - m_lastMousePos.x();
    double dy = canvasPos.y() - m_lastMousePos.y();

    if (m_dragMode == Move) {
        if (m_dragDuplicatePending) {
            if (((canvasPos - m_dragStartCanvasPos) * currentTotalScale()).manhattanLength() < QApplication::startDragDistance()) return;
            const auto start = m_dragStartCanvasPos;
            const auto copies = ProjectManager::instance()->duplicateObjects(movableSelection());
            m_dragDuplicatePending = false;
            if (copies.isEmpty()) { m_dragMode = None; return; }
            setSelectedIndexes(copies);
            beginMoveDrag(start, {});
            m_dragDuplicating = m_dragHistoryRecorded = m_dragEditedObjects = true;
            emit objectSelected(m_selectedIndex); emit selectionChanged(m_selectedIndexes);
        }
        m_dragPointerCanvasPos = canvasPos;
        updateMoveDrag(event->modifiers());
        return;
    }
    if (m_selectedIndex >= 0) {
        auto obj = ProjectManager::instance()->getObjectAt(m_selectedIndex);
        if (m_dragMode == Resize) {
            if (qFuzzyIsNull(dx) && qFuzzyIsNull(dy))
                return;
            const auto polygon = obj->selectionPolygon();
            const auto bounds = obj->getBoundingRect();
            const bool rotated = polygon.size() >= 4 && (QLineF(polygon[0], bounds.topLeft()).length() > 1e-6
                || QLineF(polygon[1], bounds.topRight()).length() > 1e-6);
            const QPointF constrainedDelta = rotated ? QPointF(dx, dy) : constrainedResizeDeltaToCanvas(
                obj->getBoundingRect(),
                m_resizeEdgeFlags,
                QPointF(dx, dy),
                ProjectManager::instance()->getCanvasWidth(),
                ProjectManager::instance()->getCanvasHeight()
            );
            const SnapResizeResult snap = rotated ? SnapResizeResult{constrainedDelta, {}} : snappedResizeDelta(
                m_selectedIndex,
                obj->getBoundingRect(),
                m_resizeEdgeFlags,
                constrainedDelta
            );
            const QPointF resizeDelta = snap.delta;
            if (qFuzzyIsNull(resizeDelta.x()) && qFuzzyIsNull(resizeDelta.y())) {
                m_activeSnapGuides = snap.guides;
                update();
                return;
            }
            const bool proportional = m_proportionalResize || event->modifiers().testFlag(Qt::ShiftModifier);
            if (!ProjectManager::instance()->canEditGeometry(m_selectedIndex, [&](BaseObject *probe) {
                probe->resizeBy(m_resizeEdgeFlags, resizeDelta.x(), resizeDelta.y(), proportional);
            })) return;
            ensureDragHistoryRecorded();
            obj->resizeBy(m_resizeEdgeFlags, resizeDelta.x(), resizeDelta.y(), proportional);
            CanvasGeometry::keepInside(
                obj.data(),
                ProjectManager::instance()->getCanvasWidth(),
                ProjectManager::instance()->getCanvasHeight()
            );
            m_activeSnapGuides = snap.guides;
            emit objectChanged();
            update();
        } else if (m_dragMode == LineEndpoint) {
            if (auto dashedLine = dynamic_cast<DashedLineObject*>(obj.data())) {
                const SnapPointResult snap = snappedPoint(QList<int>{m_selectedIndex}, canvasPos);
                if (!ProjectManager::instance()->canEditGeometry(m_selectedIndex, [&](BaseObject *probe) {
                    static_cast<DashedLineObject *>(probe)->setEndpoint(m_lineEndpointIndex, snap.point);
                })) return;
                ensureDragHistoryRecorded();
                dashedLine->setEndpoint(m_lineEndpointIndex, snap.point);
                CanvasGeometry::keepInside(dashedLine, ProjectManager::instance()->getCanvasWidth(), ProjectManager::instance()->getCanvasHeight());
                m_activeSnapGuides = snap.guides;
                emit objectChanged();
                update();
            }
        } else if (m_dragMode == Rotate && obj->supportsRotationHandle()) {
            clearSnapGuides();
            const QPointF center = m_rotationCenter;
            if (QLineF(canvasPos, center).length() < 1e-9) return;
            double angleRad = qAtan2(canvasPos.y() - center.y(), canvasPos.x() - center.x());
            // Отсчёт от положения ручки в начале жеста исключает скачок угла
            // при произвольном центре и уже повёрнутом объекте.
            double angleDeg = m_rotationStartAngle + std::remainder(qRadiansToDegrees(angleRad) - m_rotationStartPointerAngle, 360.0);
            if (event->modifiers() & Qt::ControlModifier)
                angleDeg = qRound(angleDeg / 90.0) * 90.0;
            else if (m_rotationSnapping || event->modifiers().testFlag(Qt::ShiftModifier))
                angleDeg = qRound(angleDeg / 15.0) * 15.0;
            if (!ProjectManager::instance()->canEditGeometry(m_selectedIndex, [&](BaseObject *probe) { probe->setRotation(angleDeg); }, false)) return;
            ensureDragHistoryRecorded();
            obj->setRotation(angleDeg);
            emit objectChanged();
            update();
        }
    }

    m_lastMousePos = canvasPos;
}

void ViewportPanel::mouseReleaseEvent(QMouseEvent *event)
{
    m_objectPickTimer.stop();
    if (m_suppressPickRelease) {
        m_suppressPickRelease = false;
        m_dragMode = None;
        return;
    }
    const bool pick = m_pickPending && event->button() == Qt::LeftButton && !m_dragEditedObjects;
    m_pickPending = false;

    if (m_dragMode == MarqueeSelect) {
        auto pm = ProjectManager::instance();
        QRectF marqueeRect = QRectF(m_marqueeStartPos, m_marqueeCurrentPos).normalized();

        QList<int> newSelection = m_marqueeBaseSelection;
        QSet<int> selectedSet(newSelection.begin(), newSelection.end());
        for (int i = pm->getObjectCount() - 1; i >= 0; --i) {
            auto candidate = pm->getObjectAt(i);
            if (ProjectManager::instance()->isObjectVisibleInEditor(candidate.data()) && !candidate->isSelectionLocked() && marqueeRect.intersects(candidate->getBoundingRect())) {
                const QList<int> groupMembers = pm->groupMembersForObject(i);
                const QList<int> indexes = groupMembers.isEmpty() ? QList<int>{i} : groupMembers;
                for (int index : indexes) {
                    const auto member = pm->getObjectAt(index);
                    if (!member || member->isSelectionLocked() || !ProjectManager::instance()->isObjectVisibleInEditor(member.data()) || selectedSet.contains(index))
                        continue;
                    selectedSet.insert(index);
                    newSelection.append(index);
                }
            }
        }
        std::sort(newSelection.begin(), newSelection.end());

        if (m_selectedIndexes != newSelection) {
            setSelectedIndexes(newSelection);
            emit objectSelected(m_selectedIndex);
            emit selectionChanged(m_selectedIndexes);
        }
        update();
    }

    if (m_dragEditedObjects)
        ProjectManager::instance()->finishObjectEdit();

    m_dragMode = None;
    m_lineEndpointIndex = -1;
    m_dragAxisId = -1;
    clearSnapGuides();
    m_dragLastAppliedDelta = QPointF(0.0, 0.0);
    m_dragStartObjectBounds.clear();
    m_dragHistoryRecorded = false;
    m_dragEditedObjects = false;
    m_dragDuplicatePending = m_dragDuplicating = false;
    m_dragOriginalSelection.clear();
    if (pick) {
        selectHitObject(m_nextPick);
        m_cyclePosition = event->pos();
        m_cycleCandidates = m_pickCandidates;
        m_cycleSelection = m_selectedIndexes;
    }
    update();
}

void ViewportPanel::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasFormat("application/x-avionix-object")) {
        event->acceptProposedAction();
        return;
    }

    if (!event->mimeData()->hasUrls()) {
        event->ignore();
        return;
    }

    for (const QUrl &url : event->mimeData()->urls()) {
        const QString suffix = QFileInfo(url.toLocalFile()).suffix().toLower();
        if (suffix == QStringLiteral("png") || suffix == QStringLiteral("jpg") || suffix == QStringLiteral("jpeg")
            || suffix == QStringLiteral("bmp") || suffix == QStringLiteral("svg")) {
            event->acceptProposedAction();
            return;
        }
    }

    event->ignore();
}

void ViewportPanel::dropEvent(QDropEvent *event)
{
    if (event->mimeData()->hasFormat("application/x-avionix-object")) {
        const QString typeName = QString::fromUtf8(event->mimeData()->data("application/x-avionix-object"));
        const QPointF canvasPos = mapToCanvas(event->position().toPoint());
        emit objectDropped(typeName, canvasPos);
        event->acceptProposedAction();
        return;
    }

    for (const QUrl &url : event->mimeData()->urls()) {
        const QString fileName = url.toLocalFile();
        const QString suffix = QFileInfo(fileName).suffix().toLower();
        if (suffix == QStringLiteral("png") || suffix == QStringLiteral("jpg") || suffix == QStringLiteral("jpeg")
            || suffix == QStringLiteral("bmp") || suffix == QStringLiteral("svg")) {
            emit imageDropped(fileName);
            event->acceptProposedAction();
            return;
        }
    }
    event->ignore();
}

void ViewportPanel::storeViewState()
{
    ProjectManager::instance()->setEditorViewState({m_scale, QPointF(m_offsetX, m_offsetY), m_proportionalResize, m_rotationSnapping});
}

void ViewportPanel::restoreViewState()
{
    const auto &state = ProjectManager::instance()->editorViewState();
    m_scale = state.scale; m_offsetX = state.offset.x(); m_offsetY = state.offset.y();
    m_proportionalResize = state.proportionalResize; m_rotationSnapping = state.rotationSnapping;
    update();
}

void ViewportPanel::setProportionalResize(bool enabled)
{
    m_proportionalResize = enabled;
    storeViewState();
}

void ViewportPanel::setRotationSnapping(bool enabled)
{
    m_rotationSnapping = enabled;
    storeViewState();
}
