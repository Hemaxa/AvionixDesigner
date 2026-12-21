// ObjectListPanel - панель со списком объектов проекта.

#include "ObjectListPanel.h"
#include "AppearanceManager.h"
#include <QApplication>
#include <QAction>
#include "ProjectManager.h"
#include "ElidedLabel.h"
#include "RectangleObject.h"
#include "ApplicationSettings.h"
#include <QCollator>
#include <QComboBox>
#include <QRegularExpression>
#include <QAbstractItemModel>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <QSet>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace {
// ObjectListRoles - служебные роли строк для различения объектов и редакторских групп.
enum ObjectListRoles { KindRole = Qt::UserRole, ObjectIndexRole, GroupIdRole };

// RowKind - различение строк объектов и редакторских групп в списке.
enum class RowKind { Object = 0, Group = 1 };

QString typeLabelForObject(const BaseObject *object) {
  if (!object)
    return {};
  if (const auto *copy = dynamic_cast<const SymmetryCopyObject *>(object)) return typeLabelForObject(copy->source().data());

  if (const auto *rectangle = dynamic_cast<const RectangleObject *>(object))
    return rectangle->usesAlpha() ? QStringLiteral("rectangle_a") : QStringLiteral("rectangle");

  const QString typeName = object->getTypeName();
  static const QMap<QString, QString> labels = {
      {QStringLiteral("staticgroup"), QStringLiteral("Статическое изображение")},
      {QStringLiteral("StaticGroup"), QStringLiteral("Статическое изображение")},
      {QStringLiteral("OptimizedStaticImage"), QStringLiteral("Статическое изображение")},
      {QStringLiteral("RotationObject"), QStringLiteral("rotationobject")},
      {QStringLiteral("DashedLine"), QStringLiteral("dashline")},
      {QStringLiteral("SpeedScale"), QStringLiteral("SpeedScale")},
      {QStringLiteral("PitchScale"), QStringLiteral("PitchScale")},
      {QStringLiteral("RollScale"), QStringLiteral("RollScale")},
      {QStringLiteral("CompassScale"), QStringLiteral("CompassScale")},
      {QStringLiteral("AviaHorizon"), QStringLiteral("aviahorizont")},
      {QStringLiteral("ThreeDView"), QStringLiteral("layer3d")},
      {QStringLiteral("Text"), QStringLiteral("text")},
      {QStringLiteral("Rectangle"), QStringLiteral("rectangle")},
      {QStringLiteral("image"), QStringLiteral("image")}};

  if (labels.contains(typeName))
    return labels.value(typeName);

  QString label;
  label.reserve(typeName.size() + 4);
  for (int i = 0; i < typeName.size(); ++i) {
    const QChar ch = typeName.at(i);
    if (i > 0 && ch.isUpper())
      label.append(QLatin1Char('_'));
    label.append(ch.toLower());
  }
  return label;
}

QString objectDisplayName(const QSharedPointer<BaseObject> &object) {
  if (!object)
    return {};
  return object->customName().isEmpty() ? object->getDisplayName()
                                        : object->customName();
}

QToolButton *createLockButton(QWidget *parent, QHBoxLayout *layout, bool locked) {
  auto *button = new QToolButton(parent);
  button->setObjectName("ObjectListIconButton");
  button->setProperty("selectionLock", true);
  button->setCheckable(true);
  button->setChecked(locked);
  button->setIcon(QIcon(locked ? ":/icons/icons/list/lock-on.svg"
                               : ":/icons/icons/list/lock-off.svg"));
  button->setToolTip(locked ? QStringLiteral("Разрешить выделение (Ctrl+L)")
                            : QStringLiteral("Заблокировать выделение (Ctrl+L)"));
  layout->addWidget(button, 0, Qt::AlignVCenter);
  return button;
}

QCheckBox *addExportControls(QWidget *parent, QHBoxLayout *layout,
                            const QString &type, const QString &toolTip, bool enabled) {
  auto *typeLabel = new QLabel(type, parent);
  typeLabel->setObjectName("ObjectListTypeLabel");
  typeLabel->setTextFormat(Qt::PlainText);
  typeLabel->setAlignment(Qt::AlignVCenter | Qt::AlignRight);
  typeLabel->setToolTip(type);
  // Учитываем реальный шрифт темы, в том числе на Windows и при масштабировании.
  typeLabel->ensurePolished();
  typeLabel->setFixedWidth(typeLabel->sizeHint().width());
  layout->addWidget(typeLabel, 0, Qt::AlignVCenter);

  auto *check = new QCheckBox(parent);
  check->setObjectName("ObjectExportCheck");
  check->setToolTip(QStringLiteral("%1 (Ctrl+E)").arg(toolTip));
  check->setChecked(enabled);
  check->ensurePolished();
  check->setFixedWidth(check->sizeHint().width());
  layout->addWidget(check, 0, Qt::AlignRight | Qt::AlignVCenter);
  return check;
}
} // namespace

ObjectListPanel::ObjectListPanel(QWidget *parent) : BasePanel(parent) {
  // устанавливаем имя для стилизации через QSS
  setPanelName("ObjectListPanel");

  // создаем layout
  QVBoxLayout *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto *sorting = new QHBoxLayout;
  sorting->setContentsMargins(6, 6, 6, 6);
  sorting->setSpacing(6);
  m_sortCombo = new QComboBox(this);
  m_sortCombo->setObjectName("ObjectListSortCombo");
  m_sortCombo->addItems({tr("Порядок сцены"), tr("По номеру"), tr("По имени"), tr("По типу"),
      tr("По слою"), tr("По X"), tr("По Y"), tr("По ширине"), tr("По высоте"), tr("По площади"),
      tr("По видимости"), tr("По блокировке"), tr("По экспорту")});
  m_sortCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_sortCombo->setMinimumContentsLength(8);
  m_sortCombo->setToolTip(tr("Сортировка списка сохраняет порядок отрисовки и экспорта. Группы остаются целыми."));
  sorting->addWidget(m_sortCombo, 1);
  m_sortDirection = new QToolButton(this);
  m_sortDirection->setObjectName("ObjectListSortDirection");
  m_sortDirection->setCheckable(true);
  m_sortDirection->setAccessibleName(tr("Обратный порядок сортировки"));
  sorting->addWidget(m_sortDirection);
  layout->addLayout(sorting);

  auto settings = ApplicationSettings::create();
  m_sortCombo->setCurrentIndex(qBound(0, settings.value("objectList/sort", 0).toInt(), m_sortCombo->count() - 1));
  m_sortDirection->setChecked(settings.value("objectList/descending", false).toBool());
  auto updateDirection = [this] {
    m_sortDirection->setText(m_sortDirection->isChecked() ? QStringLiteral("↓") : QStringLiteral("↑"));
    m_sortDirection->setToolTip(m_sortDirection->isChecked() ? tr("По убыванию") : tr("По возрастанию"));
  };
  updateDirection();

  // создаем виджет списка
  m_listWidget = new QListWidget(this);
  m_listWidget->setObjectName("ObjectListWidget");
  m_listWidget->viewport()->setObjectName("ObjectListViewport");
  m_listWidget->setMinimumWidth(qRound(AppearanceManager::instance()->number("objectList.minWidth")));
  m_listWidget->setSelectionMode(QAbstractItemView::ExtendedSelection);
  m_listWidget->setDragEnabled(true);
  m_listWidget->setAcceptDrops(true);
  m_listWidget->setDropIndicatorShown(true);
  m_listWidget->setDragDropMode(QAbstractItemView::InternalMove);
  m_listWidget->setDefaultDropAction(Qt::MoveAction);
  m_listWidget->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  layout->addWidget(m_listWidget);
  auto changeSorting = [this, updateDirection] {
    auto settings = ApplicationSettings::create();
    settings.setValue("objectList/sort", m_sortCombo->currentIndex());
    settings.setValue("objectList/descending", m_sortDirection->isChecked());
    updateDirection();
    refreshList();
  };
  connect(m_sortCombo, &QComboBox::currentIndexChanged, this, changeSorting);
  connect(m_sortDirection, &QToolButton::toggled, this, changeSorting);

  auto currentItem = [this]() {
    auto *focus = QApplication::focusWidget();
    for (int row = 0; row < m_listWidget->count(); ++row) {
      auto *item = m_listWidget->item(row);
      auto *widget = m_listWidget->itemWidget(item);
      if (widget && (widget == focus || widget->isAncestorOf(focus))) return item;
    }
    return m_listWidget->currentItem();
  };
  auto clickRowControl = [this, currentItem](int control) {
    auto *item = currentItem();
    if (!item) return;
    const int row = m_listWidget->row(item);
    auto *widget = m_listWidget->itemWidget(item);
    if (!widget) return;
    if (control == 2) {
      if (auto *check = widget->findChild<QCheckBox *>("ObjectExportCheck")) check->click();
    } else {
      for (auto *button : widget->findChildren<QToolButton *>("ObjectListIconButton")) {
        if (button->property("selectionLock").toBool() == (control == 1)) { button->click(); break; }
      }
    }
    // Перестройка строки после блокировки не должна мешать разблокировать её с клавиатуры.
    m_listWidget->setCurrentRow(row, QItemSelectionModel::NoUpdate);
    m_listWidget->setFocus(Qt::ShortcutFocusReason);
  };
  // RowCommand - сочетание клавиш для кнопки текущей строки.
  struct RowCommand { const char *title; const char *key; int control; };
  for (const auto &command : {RowCommand{"Видимость текущего объекта или группы", "Ctrl+Shift+H", 0},
                              RowCommand{"Блокировка текущего объекта или группы", "Ctrl+L", 1},
                              RowCommand{"Экспорт текущего объекта или группы", "Ctrl+E", 2}}) {
    auto *action = new QAction(tr(command.title), this);
    action->setShortcut(QKeySequence(command.key));
    action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(action);
    connect(action, &QAction::triggered, this, [clickRowControl, control = command.control] { clickRowControl(control); });
  }
  auto *rename = new QAction(tr("Переименовать объект или группу"), this);
  rename->setShortcut(QKeySequence("F2"));
  rename->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  addAction(rename);
  connect(rename, &QAction::triggered, this, [this, currentItem] { onItemDoubleClicked(currentItem()); });

  connect(ProjectManager::instance(), &ProjectManager::editorLayerViewChanged, this, &ObjectListPanel::refreshList);

  // подключаем сигналы
  connect(ProjectManager::instance(), &ProjectManager::projectLoaded, this,
          &ObjectListPanel::refreshList);

  connect(m_listWidget, &QListWidget::currentRowChanged, this,
          &ObjectListPanel::onRowChanged);
  connect(m_listWidget, &QListWidget::itemSelectionChanged, this,
          &ObjectListPanel::onSelectionChanged);
  connect(m_listWidget, &QListWidget::itemDoubleClicked, this,
          &ObjectListPanel::onItemDoubleClicked);
  connect(m_listWidget->model(), &QAbstractItemModel::rowsMoved, this,
          &ObjectListPanel::onRowsMoved);
}

void ObjectListPanel::refreshList() {
  m_refreshing = true;
  const QSignalBlocker blocker(m_listWidget);
  const QList<int> preservedSelection = selectedObjectIndexes();
  m_listWidget->clear();

  auto pm = ProjectManager::instance();
  const auto &objects = pm->getObjects();
  const int sortMode = m_sortCombo->currentIndex();
  const bool descending = m_sortDirection->isChecked();
  const bool manualOrder = sortMode == 0 && !descending;
  m_listWidget->setDragEnabled(manualOrder);
  m_listWidget->setAcceptDrops(manualOrder);
  m_listWidget->setDragDropMode(manualOrder ? QAbstractItemView::InternalMove : QAbstractItemView::NoDragDrop);
  m_listWidget->setToolTip(manualOrder ? QString() : tr("Для изменения порядка сцены перетаскиванием выберите «Порядок сцены» по возрастанию."));
  const QList<ProjectManager::ObjectGroup> groups = pm->objectGroups();
  int minimumRowWidth = 0;
  QMap<int, ProjectManager::ObjectGroup> groupByFirstMember;
  QSet<int> groupedMembers;
  for (const auto &group : groups) {
    if (group.members.isEmpty())
      continue;
    QList<int> members = group.members;
    std::sort(members.begin(), members.end());
    groupByFirstMember.insert(members.first(), group);
    for (int member : members)
      groupedMembers.insert(member);
  }

  auto addObjectRow = [&](int index, bool grouped) {
    const auto &obj = objects[index];

    const QString name = objectDisplayName(obj);
    const QString typeText = typeLabelForObject(obj.data());
    const QString text = name;

    QListWidgetItem *item = new QListWidgetItem();
    item->setData(KindRole, static_cast<int>(RowKind::Object));
    item->setData(ObjectIndexRole, index);
    item->setData(GroupIdRole, -1);
    item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled |
                   Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
    if (obj->isSelectionLocked())
      item->setFlags(item->flags() & ~Qt::ItemIsSelectable & ~Qt::ItemIsDragEnabled);
    m_listWidget->addItem(item);
    item->setHidden(!pm->isObjectOnVisibleLayer(obj.data()));

    auto *rowWidget = new QWidget(m_listWidget);
    rowWidget->setObjectName("ObjectListRowWidget");
    auto *rowLayout = new QHBoxLayout(rowWidget);
    rowLayout->setContentsMargins(grouped ? 24 : 6, 0, 6, 0);
    rowLayout->setSpacing(6);
    rowLayout->setAlignment(Qt::AlignVCenter);

    auto *eyeButton = new QToolButton(rowWidget);
    eyeButton->setObjectName("ObjectListIconButton");
    eyeButton->setIcon(
        QIcon(obj->isViewVisible()
                  ? QStringLiteral(":/icons/icons/list/eye-on.svg")
                  : QStringLiteral(":/icons/icons/list/eye-off.svg")));
    eyeButton->setToolTip(obj->isViewVisible()
                              ? QStringLiteral("Скрыть на холсте")
                              : QStringLiteral("Показать на холсте"));
    eyeButton->setToolTip(QStringLiteral("%1 (Ctrl+Shift+H)").arg(eyeButton->toolTip()));
    rowLayout->addWidget(eyeButton, 0, Qt::AlignVCenter);

    auto *lockButton = createLockButton(rowWidget, rowLayout, obj->isSelectionLocked());
    connect(lockButton, &QToolButton::clicked, this, [this, index](bool locked) {
      ProjectManager::instance()->setObjectSelectionLocked(index, locked);
      refreshList();
      onSelectionChanged();
    });

    auto *label = new ElidedLabel(text, rowWidget);
    label->setObjectName("ObjectListRowLabel");
    label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    label->setWordWrap(false);
    label->setToolTip(text);
    rowLayout->addWidget(label, 1, Qt::AlignVCenter);

    if (pm->isSymmetryCopy(index)) {
      auto *detach = new QToolButton(rowWidget);
      detach->setObjectName("ObjectListIconButton");
      detach->setProperty("symmetryDetach", true);
      detach->setAccessibleName(tr("Сделать копию независимой"));
      detach->setToolTip(tr("Сделать независимым объектом. Вернуть связь можно через отмену действия."));
      detach->setIcon(QIcon(":/icons/icons/list/symmetry-copy.svg"));
      rowLayout->addWidget(detach, 0, Qt::AlignVCenter);
      connect(detach, &QToolButton::clicked, this, [this, index] {
        if (ProjectManager::instance()->detachSymmetryCopy(index)) { refreshList(); onSelectionChanged(); }
      });
    }

    if (obj->isStaticImageOptimized() || obj->isStaticImageEditing()) {
      auto *badge = new QLabel(rowWidget);
      badge->setObjectName("StaticOptimizationBadge");
      badge->setPixmap(QIcon(":/icons/icons/list/optimized.svg").pixmap(22, 22));
      badge->setToolTip(obj->isStaticImageEditing() ? tr("Редактируется в отдельном окне; размер зафиксирован") : tr("Оптимизировано; размер зафиксирован"));
      rowLayout->addWidget(badge, 0, Qt::AlignVCenter);
    }
    auto *exportCheck = addExportControls(rowWidget, rowLayout, typeText,
        QStringLiteral("Экспортировать в XML"), obj->isExportEnabled());
    if (pm->isSymmetryCopy(index)) {
      exportCheck->setEnabled(false);
      exportCheck->setToolTip(tr("Зависимая копия хранится в редакторе. Для экспорта сделайте её независимой значком копии."));
    }
    rowWidget->ensurePolished();
    minimumRowWidth = qMax(minimumRowWidth, rowLayout->minimumSize().width());

    item->setSizeHint(QSize(0, rowWidget->minimumHeight()));
    m_listWidget->setItemWidget(item, rowWidget);

    connect(eyeButton, &QToolButton::clicked, this, [this, index]() {
      auto object = ProjectManager::instance()->getObjectAt(index);
      if (!object)
        return;
      ProjectManager::instance()->setObjectViewVisible(
          index, !object->isViewVisible());
      refreshList();
    });

    connect(exportCheck, &QCheckBox::toggled, this, [index](bool checked) {
      ProjectManager::instance()->setObjectExportEnabled(index, checked);
    });
  };

  auto addGroupRow = [&](const ProjectManager::ObjectGroup &group) {
    const QList<int> members = group.members;
    bool anyVisible = false;
    bool allLocked = !members.isEmpty();
    bool allExportEnabled = !members.isEmpty();
    bool hasExportableObjects = false;
    for (int member : members) {
      const auto object = pm->getObjectAt(member);
      if (!object)
        continue;
      anyVisible = anyVisible || object->isViewVisible();
      allLocked = allLocked && object->isSelectionLocked();
      if (!pm->isSymmetryCopy(member)) {
        hasExportableObjects = true;
        allExportEnabled = allExportEnabled && object->isExportEnabled();
      }
    }

    QListWidgetItem *item = new QListWidgetItem();
    item->setData(KindRole, static_cast<int>(RowKind::Group));
    item->setData(ObjectIndexRole, -1);
    item->setData(GroupIdRole, group.id);
    item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled |
                   Qt::ItemIsDropEnabled);
    if (allLocked)
      item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
    m_listWidget->addItem(item);
    item->setHidden(std::none_of(members.cbegin(), members.cend(), [pm](int index) { return pm->isObjectOnVisibleLayer(pm->getObjectAt(index).data()); }));

    auto *rowWidget = new QWidget(m_listWidget);
    rowWidget->setObjectName("ObjectListGroupRowWidget");
    auto *rowLayout = new QHBoxLayout(rowWidget);
    rowLayout->setContentsMargins(6, 0, 6, 0);
    rowLayout->setSpacing(6);
    rowLayout->setAlignment(Qt::AlignVCenter);

    auto *eyeButton = new QToolButton(rowWidget);
    eyeButton->setObjectName("ObjectListIconButton");
    eyeButton->setIcon(
        QIcon(anyVisible ? QStringLiteral(":/icons/icons/list/eye-on.svg")
                         : QStringLiteral(":/icons/icons/list/eye-off.svg")));
    eyeButton->setToolTip(anyVisible
                              ? QStringLiteral("Скрыть группу на холсте")
                              : QStringLiteral("Показать группу на холсте"));
    eyeButton->setToolTip(QStringLiteral("%1 (Ctrl+Shift+H)").arg(eyeButton->toolTip()));
    rowLayout->addWidget(eyeButton, 0, Qt::AlignVCenter);

    auto *lockButton = createLockButton(rowWidget, rowLayout, allLocked);
    connect(lockButton, &QToolButton::clicked, this, [this, groupId = group.id](bool locked) {
      ProjectManager::instance()->setGroupSelectionLocked(groupId, locked);
      refreshList();
      onSelectionChanged();
    });

    auto *label = new ElidedLabel(group.name, rowWidget);
    label->setObjectName("ObjectListRowLabel");
    label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    label->setToolTip(group.name);
    rowLayout->addWidget(label, 1, Qt::AlignVCenter);

    auto *exportCheck = addExportControls(rowWidget, rowLayout, QStringLiteral("Группа"),
        QStringLiteral("Экспортировать группу в XML"), hasExportableObjects && allExportEnabled);
    exportCheck->setEnabled(hasExportableObjects);
    rowWidget->ensurePolished();
    minimumRowWidth = qMax(minimumRowWidth, rowLayout->minimumSize().width());

    item->setSizeHint(QSize(0, rowWidget->minimumHeight()));
    m_listWidget->setItemWidget(item, rowWidget);

    connect(eyeButton, &QToolButton::clicked, this,
            [this, groupId = group.id, anyVisible]() {
              ProjectManager::instance()->setGroupViewVisible(groupId,
                                                              !anyVisible);
              refreshList();
            });

    connect(exportCheck, &QCheckBox::toggled, this,
            [groupId = group.id](bool checked) {
              ProjectManager::instance()->setGroupExportEnabled(groupId,
                                                                checked);
            });
  };

  QCollator collator;
  collator.setNumericMode(true);
  collator.setCaseSensitivity(Qt::CaseInsensitive);
  auto numberOf = [&](int index) {
    static const QRegularExpression prefix(QStringLiteral("^([0-9]+)\\."));
    const auto match = prefix.match(objectDisplayName(objects[index]));
    return match.hasMatch() ? match.captured(1).toLongLong() : qint64(index + 1);
  };
  auto less = [&](int a, int b, bool groups) {
    const bool ga = groups && groupByFirstMember.contains(a), gb = groups && groupByFirstMember.contains(b);
    auto bounds = [&](int index, bool group) {
      QRectF rect = objects[index]->getBoundingRect();
      if (group) for (int member : groupByFirstMember.value(index).members) rect = rect.united(objects[member]->getBoundingRect());
      return rect;
    };
    const QRectF ra = sortMode >= 5 && sortMode <= 9 ? bounds(a, ga) : QRectF();
    const QRectF rb = sortMode >= 5 && sortMode <= 9 ? bounds(b, gb) : QRectF();
    auto members = [&](int index, bool group) {
      return group ? groupByFirstMember.value(index).members : QList<int>{index};
    };
    auto number = [&](int index, bool group) {
      qint64 value = numberOf(index);
      if (group) for (int member : groupByFirstMember.value(index).members) value = qMin(value, numberOf(member));
      return value;
    };
    auto flag = [&](int index, bool group, int mode) {
      const auto indexes = members(index, group);
      bool any = false, all = true, exportable = false;
      for (int member : indexes) {
        const auto &object = objects[member];
        if (mode == 10) any = any || object->isViewVisible();
        if (mode == 11) all = all && object->isSelectionLocked();
        if (mode == 12 && !pm->isSymmetryCopy(member)) {
          exportable = true; all = all && object->isExportEnabled();
        }
      }
      return mode == 10 ? any : mode == 11 ? all : exportable && all;
    };
    int comparison = 0;
    auto numeric = [&](double x, double y) { comparison = x < y ? -1 : x > y ? 1 : 0; };
    auto text = [&](const QString &x, const QString &y) { comparison = collator.compare(x, y); };
    switch (sortMode) {
    case 0: numeric(a, b); break;
    case 1: numeric(number(a, ga), number(b, gb)); break;
    case 2: text(ga ? groupByFirstMember.value(a).name : objectDisplayName(objects[a]), gb ? groupByFirstMember.value(b).name : objectDisplayName(objects[b])); break;
    case 3: text(ga ? tr("Группа") : typeLabelForObject(objects[a].data()), gb ? tr("Группа") : typeLabelForObject(objects[b].data())); break;
    case 4: text(pm->editorLayerName(objects[a]->editorLayerId()), pm->editorLayerName(objects[b]->editorLayerId())); break;
    case 5: numeric(ra.left(), rb.left()); break;
    case 6: numeric(ra.top(), rb.top()); break;
    case 7: numeric(ra.width(), rb.width()); break;
    case 8: numeric(ra.height(), rb.height()); break;
    case 9: numeric(ra.width() * ra.height(), rb.width() * rb.height()); break;
    case 10: case 11: case 12: numeric(flag(a, ga, sortMode), flag(b, gb, sortMode)); break;
    }
    if (!comparison) return a < b;
    return descending ? comparison > 0 : comparison < 0;
  };
  QList<int> rows;
  for (int i = 0; i < objects.size(); ++i)
    if (!groupedMembers.contains(i) || groupByFirstMember.contains(i)) rows.append(i);
  if (!manualOrder) std::stable_sort(rows.begin(), rows.end(), [&](int a, int b) { return less(a, b, true); });
  // Сортируем блоки групп и отдельно их содержимое, не меняя индексы проекта.
  for (int i : rows) {
    if (groupedMembers.contains(i) && !groupByFirstMember.contains(i))
      continue;

    if (groupByFirstMember.contains(i)) {
      const ProjectManager::ObjectGroup group = groupByFirstMember.value(i);
      addGroupRow(group);
      QList<int> members = group.members;
      std::stable_sort(members.begin(), members.end(), [&](int a, int b) { return less(a, b, false); });
      for (int member : members) {
        if (member >= 0 && member < objects.size())
          addObjectRow(member, true);
      }
      continue;
    }

    addObjectRow(i, false);
  }

  // Оставляем место для рамки, отступов строк и вертикальной прокрутки.
  // При сужении сокращается имя, а тип и флажок остаются целыми.
  const int listChromeWidth = 2 * m_listWidget->frameWidth() + 16
      + m_listWidget->verticalScrollBar()->sizeHint().width();
  m_listWidget->setMinimumWidth(qMax(qRound(AppearanceManager::instance()->number("objectList.minWidth")), minimumRowWidth + listChromeWidth));

  int currentRow = -1;
  QSet<int> selectedSet(preservedSelection.begin(), preservedSelection.end());
  for (int row = 0; row < m_listWidget->count(); ++row) {
    auto *item = m_listWidget->item(row);
    if (item->data(KindRole).toInt() != static_cast<int>(RowKind::Object))
      continue;
    const int objectIndex = item->data(ObjectIndexRole).toInt();
    if (item->isHidden() || !selectedSet.contains(objectIndex) || !(item->flags() & Qt::ItemIsSelectable))
      continue;
    item->setSelected(true);
    if (currentRow < 0)
      currentRow = row;
  }
  if (currentRow >= 0) {
    m_listWidget->setCurrentRow(currentRow, QItemSelectionModel::NoUpdate);
  }
  m_refreshing = false;
}

void ObjectListPanel::selectRows(const QList<int> &indexes) {
  const QSignalBlocker blocker(m_listWidget);
  m_refreshing = true;
  m_listWidget->clearSelection();

  int currentRow = -1;
  QSet<int> selectedSet(indexes.begin(), indexes.end());
  for (int row = 0; row < m_listWidget->count(); ++row) {
    auto *item = m_listWidget->item(row);
    if (!item ||
        item->data(KindRole).toInt() != static_cast<int>(RowKind::Object))
      continue;
    const int objectIndex = item->data(ObjectIndexRole).toInt();
    if (item->isHidden() || !selectedSet.contains(objectIndex) || !(item->flags() & Qt::ItemIsSelectable))
      continue;
    item->setSelected(true);
    if (currentRow < 0)
      currentRow = row;
  }

  m_listWidget->setCurrentRow(currentRow, QItemSelectionModel::NoUpdate);
  m_refreshing = false;
}

void ObjectListPanel::onRowChanged(int row) {
  if (m_refreshing)
    return;

  if (m_listWidget->selectedItems().size() <= 1) {
    const auto *item = m_listWidget->item(row);
    if (!item)
      return;
    if (!(item->flags() & Qt::ItemIsSelectable))
      return;
    emit objectSelected(item->data(KindRole).toInt() ==
                                static_cast<int>(RowKind::Object)
                            ? item->data(ObjectIndexRole).toInt()
                            : -1);
  }
}

void ObjectListPanel::onSelectionChanged() {
  if (m_refreshing)
    return;

  const QList<int> indexes = selectedObjectIndexes();

  emit selectionChanged(indexes);
  emit objectSelected(indexes.size() == 1 ? indexes.first() : -1);
}

void ObjectListPanel::onRowsMoved(const QModelIndex &parent, int start, int end,
                                  const QModelIndex &destination, int row) {
  Q_UNUSED(parent);
  Q_UNUSED(start);
  Q_UNUSED(end);
  Q_UNUSED(destination);
  Q_UNUSED(row);

  if (m_refreshing || m_sortCombo->currentIndex() != 0 || m_sortDirection->isChecked())
    return;

  const QList<int> selectedSourceIndexes = selectedObjectIndexes();

  QList<int> order;
  order.reserve(m_listWidget->count());

  for (int row = 0; row < m_listWidget->count(); ++row) {
    QListWidgetItem *item = m_listWidget->item(row);
    if (item->data(KindRole).toInt() == static_cast<int>(RowKind::Object))
      order.append(item->data(ObjectIndexRole).toInt());
  }

  auto *project = ProjectManager::instance();
  if (order.size() != project->getObjectCount() ||
      !project->reorderObjects(order)) {
    refreshList();
    return;
  }

  QList<int> newSelection;
  for (int row = 0; row < order.size(); ++row) {
    if (selectedSourceIndexes.contains(order[row]))
      newSelection.append(row);
  }

  refreshList();
  selectRows(newSelection);
  emit selectionChanged(newSelection);
  emit objectSelected(newSelection.size() == 1 ? newSelection.first() : -1);
}

void ObjectListPanel::onItemDoubleClicked(QListWidgetItem *item) {
  if (!item)
    return;

  auto *project = ProjectManager::instance();
  const bool isObject =
      item->data(KindRole).toInt() == static_cast<int>(RowKind::Object);
  const QString title =
      isObject ? QStringLiteral("Имя объекта") : QStringLiteral("Имя группы");
  QString currentName;
  if (isObject) {
    const int index = item->data(ObjectIndexRole).toInt();
    const auto object = project->getObjectAt(index);
    if (!object)
      return;
    currentName = objectDisplayName(object);
  } else {
    currentName = project->groupName(item->data(GroupIdRole).toInt());
  }

  bool ok = false;
  const QString newName =
      QInputDialog::getText(this, title, QStringLiteral("Название:"),
                            QLineEdit::Normal, currentName, &ok);
  if (!ok)
    return;

  if (isObject) {
    project->renameObject(item->data(ObjectIndexRole).toInt(), newName);
  } else {
    project->renameGroup(item->data(GroupIdRole).toInt(), newName);
  }
}

QList<int> ObjectListPanel::selectedObjectIndexes() const {
  QList<int> indexes;
  QSet<int> seen;
  auto *project = ProjectManager::instance();

  for (int row = 0; row < m_listWidget->count(); ++row) {
    const auto *item = m_listWidget->item(row);
    if (!item || !item->isSelected())
      continue;

    if (item->data(KindRole).toInt() == static_cast<int>(RowKind::Object)) {
      const int index = item->data(ObjectIndexRole).toInt();
      const auto object = project->getObjectAt(index);
      if (object && project->isObjectVisibleInEditor(object.data()) && !object->isSelectionLocked() && !seen.contains(index)) {
        seen.insert(index);
        indexes.append(index);
      }
      continue;
    }

    const QList<int> members =
        project->groupMembers(item->data(GroupIdRole).toInt());
    for (int index : members) {
      const auto object = project->getObjectAt(index);
      if (object && project->isObjectVisibleInEditor(object.data()) && !object->isSelectionLocked() && !seen.contains(index)) {
        seen.insert(index);
        indexes.append(index);
      }
    }
  }

  std::sort(indexes.begin(), indexes.end());
  return indexes;
}
