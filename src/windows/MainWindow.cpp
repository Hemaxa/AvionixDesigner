// MainWindow - главное окно приложения, которое собирает рабочее пространство и служебные панели.

#include "MainWindow.h"
#include <QSignalBlocker>
#include "LayersPanel.h"

#include "AircraftPositionPanel.h"
#include "AppearanceManager.h"
#include "EditorWorkspacePanel.h"
#include "FontExportDialog.h"
#include "FpgaSchemaRegistry.h"
#include "FpgaSimulatorPanel.h"
#include "FpgaStreamingPanel.h"
#include "NewProjectDialog.h"
#include "ObjectLibraryPanel.h"
#include "ObjectListPanel.h"
#include "ObjectPropertiesPanel.h"
#include "StaticImageEditorPanel.h"
#include "ProjectManager.h"
#include "SelectionToolStrip.h"
#include "SettingsWindow.h"
#include "TextObject.h"
#include "ViewportPanel.h"
#include "ViewportSettingsPanel.h"
#include "fpga/FpgaProjectPacketBuilder.h"
#include "fpga/compiler/FpgaResourceLimits.h"
#include "RectangleObject.h"

#include <QAction>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QMenu>
#include <QMenuBar>
#include <QLayout>
#include <QMessageBox>
#include <QPointF>
#include <QSet>
#include "ApplicationSettings.h"
#include <QScreen>
#include <QScrollArea>
#include <QTimer>

#include <algorithm>

namespace {
constexpr int kDefaultFpgaSimulatorDockWidth = 620;
constexpr int kDefaultFpgaSimulatorDockHeight = 420;
constexpr int kDefaultAircraftPositionDockWidth = 1030;
constexpr int kDefaultAircraftPositionDockHeight = 460;
constexpr int kDefaultLayersDockWidth = 480;
constexpr int kDefaultLayersDockHeight = 350;
constexpr int kDefaultStaticEditorDockWidth = 1240;
constexpr int kDefaultStaticEditorDockHeight = 900;

QString fontExportKey(const QString &family, int pixelSize) {
  return family + QLatin1Char('\n') + QString::number(pixelSize);
}

QPoint clampedDockPosition(const QRect &availableGeometry, const QSize &dockSize,
                           QPoint position) {
  const int maxX =
      std::max(availableGeometry.left(),
               availableGeometry.right() - dockSize.width());
  const int maxY =
      std::max(availableGeometry.top(),
               availableGeometry.bottom() - dockSize.height());
  position.setX(std::clamp(position.x(), availableGeometry.left(), maxX));
  position.setY(std::clamp(position.y(), availableGeometry.top(), maxY));
  return position;
}

QStringList detectedAlphabetGroups(const QString &characters) {
  QSet<QString> groups;
  for (const QChar ch : characters) {
    const ushort code = ch.unicode();
    if (ch.isDigit()) {
      groups.insert(QStringLiteral("digits"));
    } else if (code >= 'A' && code <= 'Z') {
      groups.insert(QStringLiteral("latin_upper"));
    } else if (code >= 'a' && code <= 'z') {
      groups.insert(QStringLiteral("latin_lower"));
    } else if ((code >= 0x0410 && code <= 0x042F) || code == 0x0401) {
      groups.insert(QStringLiteral("cyrillic_upper"));
    } else if ((code >= 0x0430 && code <= 0x044F) || code == 0x0451) {
      groups.insert(QStringLiteral("cyrillic_lower"));
    } else if (QStringLiteral("α°+-/").contains(ch)) {
      groups.insert(QStringLiteral("symbols"));
    }
  }

  QStringList ordered;
  const QStringList groupOrder = {
      QStringLiteral("digits"),         QStringLiteral("latin_upper"),
      QStringLiteral("latin_lower"),    QStringLiteral("cyrillic_upper"),
      QStringLiteral("cyrillic_lower"), QStringLiteral("symbols")};
  for (const QString &group : groupOrder) {
    if (groups.contains(group))
      ordered.append(group);
  }
  return ordered;
}
} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
  setWindowTitle("Avionix Designer");
  setObjectName("MainWindow");
  setDockNestingEnabled(false);
  setAnimated(true);
  setDockOptions(dockOptions() & ~QMainWindow::AllowNestedDocks &
                 ~QMainWindow::AllowTabbedDocks &
                 ~QMainWindow::GroupedDragging);

  auto settings = ApplicationSettings::create();
  AppearanceManager::instance()->applyAvionixTheme();

  createWidgets();
  createMenus();
  connectSignals();
  restoreLayoutSettings();

  if (settings.value("autoLoad", false).toBool()) {
    const QString lastProject = settings.value("lastProject").toString();
    if (!lastProject.isEmpty() && QFile::exists(lastProject)) {
      if (ProjectManager::instance()->loadFromFile(lastProject))
        updateWindowTitle();
    }
  }

  showMaximized();
}

void MainWindow::onNewProject() {
  if (!m_newProjectDialog) {
    m_newProjectDialog = new NewProjectDialog(this);
  }

  if (m_newProjectDialog->exec() != QDialog::Accepted)
    return;

  const QString name = m_newProjectDialog->projectName();

  ProjectManager::instance()->createNewProject(
      name, m_newProjectDialog->canvasWidth(),
      m_newProjectDialog->canvasHeight(), m_newProjectDialog->backgroundColor(),
      QString());

  m_objectList->refreshList();
  m_objectList->selectRows({});
  m_objectProperties->clearProperties();
  m_viewport->setSelectedIndexes({});
  m_viewport->resetView();
  setSelectionState(false);
  updateWindowTitle();
}

void MainWindow::onOpenFile() {
  const QString fileName =
      QFileDialog::getOpenFileName(this, "Открыть проект или XML", QString(),
                                   "XML (*.xml *.XML);;Все файлы (*.*)");

  if (!fileName.isEmpty()) {
    auto *project = ProjectManager::instance();
    if (!project->loadFromFile(fileName)) {
      const QString details = project->lastErrorMessage().isEmpty()
                                  ? tr("Файл не загружен.")
                                  : project->lastErrorMessage();
      QMessageBox::warning(this, tr("Не удалось открыть XML"),
                           tr("Файл:\n%1\n\n%2").arg(fileName, details));
      return;
    }

    auto settings = ApplicationSettings::create();
    settings.setValue("lastProject", fileName);
    m_objectList->refreshList();
    m_objectList->selectRows({});
    m_objectProperties->clearProperties();
    m_viewport->setSelectedIndexes({});
    setSelectionState(false);
    updateWindowTitle();
  }
}

void MainWindow::onSaveFile() {
  auto *project = ProjectManager::instance();
  if (project->getFilePath().isEmpty()) {
    onSaveFileAs();
    return;
  }

  if (!configureFontExportAlphabets())
    return;

  if (!project->saveToFile()) {
    QMessageBox::warning(this, tr("Не удалось сохранить XML"), project->lastErrorMessage());
  }
}

void MainWindow::onSaveFileAs() {
  auto *project = ProjectManager::instance();

  const QString fileName = QFileDialog::getSaveFileName(
      this, "Сохранить проект как",
      project->getFilePath().isEmpty() ? project->getProjectName() + ".xml"
                                       : project->getFilePath(),
      "XML (*.xml)");

  if (!fileName.isEmpty()) {
    if (!configureFontExportAlphabets())
      return;

    if (!project->saveToFile(fileName)) {
      QMessageBox::warning(this, tr("Не удалось сохранить XML"), project->lastErrorMessage());
      return;
    }
    auto settings = ApplicationSettings::create();
    settings.setValue("lastProject", fileName);
    updateWindowTitle();
  }
}

void MainWindow::onImportImage(bool rotating) {
  const QString fileName = QFileDialog::getOpenFileName(
      this, rotating ? "Добавить вращающееся изображение" : "Добавить статическое изображение", QString(),
      "Изображения (*.png *.jpg *.jpeg *.bmp *.svg)");

  if (fileName.isEmpty())
    return;

  const int index =
      ProjectManager::instance()->importImage(fileName, rotating);
  if (index < 0)
    return;

  m_objectList->refreshList();
  m_objectList->selectRows({index});
  m_viewport->setSelectedIndexes({index});
  m_objectProperties->showObjectProperties(index);
  setSelectionState(true);
  m_viewport->update();
}

void MainWindow::updateWindowTitle() {
  auto *project = ProjectManager::instance();
  setWindowTitle(
      QString("Avionix Designer - %1").arg(project->getProjectName()));
}

void MainWindow::openSettings() {
  if (!m_settingsWindow) {
    m_settingsWindow = new SettingsWindow(this);
    connect(m_settingsWindow, &SettingsWindow::settingsReset, this,
            &MainWindow::resetToDefaultLayout);
  }

  m_settingsWindow->show();
  m_settingsWindow->raise();
  m_settingsWindow->activateWindow();
}

void MainWindow::createWidgets() {
  m_workspacePanel = new EditorWorkspacePanel(this);
  setCentralWidget(m_workspacePanel);

  m_viewport = m_workspacePanel->viewport();
  m_selectionToolStrip = m_workspacePanel->selectionToolStrip();
  m_layers = new LayersPanel(this);
  m_layersDock = new QDockWidget(tr("Слои"), this);
  m_layersDock->setObjectName("LayersDock");
  m_layersDock->setWidget(m_layers);
  m_layersDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  m_layersDock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
  addDockWidget(Qt::RightDockWidgetArea, m_layersDock);
  m_layersDock->setFloating(true);
  m_layersDock->resize(kDefaultLayersDockWidth, kDefaultLayersDockHeight);
  m_layersDock->hide();
  m_objectList = new ObjectListPanel(this);
  m_objectProperties = new ObjectPropertiesPanel(this);
  m_objectLibrary = new ObjectLibraryPanel(this);
  m_viewportSettings = new ViewportSettingsPanel(this);
  m_fpgaStreaming = new FpgaStreamingPanel(this);
  m_fpgaSimulator = new FpgaSimulatorPanel(this);
  m_aircraftPosition = new AircraftPositionPanel(this);
  m_fpgaSimulatorUpdateTimer = new QTimer(this);
  m_fpgaSimulatorUpdateTimer->setSingleShot(true);
  m_fpgaSimulatorUpdateTimer->setInterval(180);

  m_objectListDock = new QDockWidget("Список объектов", this);
  m_objectListDock->setObjectName("ObjectListDock");
  m_objectListDock->setWidget(m_objectList);
  m_objectListDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  m_objectListDock->setFeatures(QDockWidget::DockWidgetClosable |
                                QDockWidget::DockWidgetMovable |
                                QDockWidget::DockWidgetFloatable);

  m_objectPropertiesDock = new QDockWidget("Свойства объекта", this);
  m_objectPropertiesDock->setObjectName("ObjectPropertiesDock");
  m_objectPropertiesDock->setWidget(m_objectProperties);
  m_objectPropertiesDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  m_objectPropertiesDock->setFeatures(QDockWidget::DockWidgetClosable |
                                      QDockWidget::DockWidgetMovable |
                                      QDockWidget::DockWidgetFloatable);

  m_viewportSettingsDock = new QDockWidget("Настройки рабочей области", this);
  m_viewportSettingsDock->setObjectName("ViewportSettingsDock");
  m_viewportSettingsDock->setWidget(m_viewportSettings);
  m_viewportSettingsDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  m_viewportSettingsDock->setFeatures(QDockWidget::DockWidgetClosable |
                                      QDockWidget::DockWidgetMovable |
                                      QDockWidget::DockWidgetFloatable);

  m_objectLibraryDock = new QDockWidget("Библиотека объектов", this);
  m_objectLibraryDock->setObjectName("ObjectLibraryDock");
  m_objectLibraryDock->setWidget(m_objectLibrary);
  m_objectLibraryDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  m_objectLibraryDock->setFeatures(QDockWidget::DockWidgetClosable |
                                   QDockWidget::DockWidgetMovable |
                                   QDockWidget::DockWidgetFloatable);

  addDockWidget(Qt::RightDockWidgetArea, m_objectListDock);
  addDockWidget(Qt::RightDockWidgetArea, m_objectPropertiesDock);
  splitDockWidget(m_objectListDock, m_objectPropertiesDock, Qt::Vertical);

  m_fpgaStreamingDock = new QDockWidget("Управление ПЛИС", this);
  m_fpgaStreamingDock->setObjectName("FpgaStreamingDock");
  m_fpgaStreamingDock->setWidget(m_fpgaStreaming);
  m_fpgaStreamingDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  m_fpgaStreamingDock->setFeatures(QDockWidget::DockWidgetClosable |
                                   QDockWidget::DockWidgetMovable |
                                   QDockWidget::DockWidgetFloatable);

  m_fpgaSimulatorDock = new QDockWidget("Симулятор ПЛИС", this);
  m_fpgaSimulatorDock->setObjectName("FpgaSimulatorDock");
  m_fpgaSimulatorDock->setWidget(m_fpgaSimulator);
  m_fpgaSimulatorDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  m_fpgaSimulatorDock->setFeatures(QDockWidget::DockWidgetClosable |
                                   QDockWidget::DockWidgetMovable |
                                   QDockWidget::DockWidgetFloatable);

  m_aircraftPositionDock = new QDockWidget("Позиционирование самолета", this);
  m_aircraftPositionDock->setObjectName("AircraftPositionDock");
  m_aircraftPositionDock->setWidget(m_aircraftPosition);
  m_aircraftPositionDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  m_aircraftPositionDock->setFeatures(QDockWidget::DockWidgetClosable |
                                      QDockWidget::DockWidgetMovable |
                                      QDockWidget::DockWidgetFloatable);

  addDockWidget(Qt::BottomDockWidgetArea, m_viewportSettingsDock);
  addDockWidget(Qt::BottomDockWidgetArea, m_objectLibraryDock);
  addDockWidget(Qt::BottomDockWidgetArea, m_fpgaStreamingDock);

  splitDockWidget(m_viewportSettingsDock, m_objectLibraryDock, Qt::Horizontal);
  splitDockWidget(m_objectLibraryDock, m_fpgaStreamingDock, Qt::Horizontal);

  addDockWidget(Qt::BottomDockWidgetArea, m_fpgaSimulatorDock);
  m_fpgaSimulatorDock->setFloating(true);
  m_fpgaSimulatorDock->hide();

  addDockWidget(Qt::BottomDockWidgetArea, m_aircraftPositionDock);
  m_aircraftPositionDock->setFloating(true);
  m_aircraftPositionDock->hide();
  m_staticImageEditor = new StaticImageEditorPanel(this);
  m_staticImageEditorDock = new QDockWidget(tr("Редактирование статических изображений"), this);
  m_staticImageEditorDock->setObjectName("StaticImageEditorDock");
  m_staticImageEditorDock->setWidget(m_staticImageEditor);
  m_staticImageEditorDock->setAllowedAreas(Qt::AllDockWidgetAreas);
  addDockWidget(Qt::RightDockWidgetArea, m_staticImageEditorDock);
  m_staticImageEditorDock->setFloating(true);
  const QRect staticEditorScreen = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1080);
  m_staticImageEditorDock->resize(qMin(kDefaultStaticEditorDockWidth, staticEditorScreen.width() - 32),
                                 qMin(kDefaultStaticEditorDockHeight, staticEditorScreen.height() - 48));
  m_staticImageEditorDock->move(clampedDockPosition(staticEditorScreen, m_staticImageEditorDock->size(), frameGeometry().topLeft() + QPoint(60, 60)));
  m_staticImageEditorDock->hide();
  applyDefaultFloatingDockSizes();
}

void MainWindow::showEvent(QShowEvent *event) {
  QMainWindow::showEvent(event);

  if (!m_initialSizesSet) {
    m_initialSizesSet = true;
    auto settings = ApplicationSettings::create();
    if (!settings.contains("windowState")) {
      QTimer::singleShot(0, this, &MainWindow::setupDockSizes);
    }
  }
}

void MainWindow::setupDockSizes() {
  const int windowW = width();
  const int windowH = height();

  const int rightPanelWidth = qMax(300, static_cast<int>(windowW * 0.25));
  resizeDocks({m_objectListDock}, {rightPanelWidth}, Qt::Horizontal);

  const int objectListHeight = static_cast<int>(windowH * 0.32);
  const int objectPropsHeight = static_cast<int>(windowH * 0.48);
  resizeDocks({m_objectListDock, m_objectPropertiesDock},
              {objectListHeight, objectPropsHeight}, Qt::Vertical);

  // Стартовая высота вмещает перенесенные строки, а не обрезает их посередине.
  int bottomHeight = 96;
  const QList<QWidget *> tools = {m_viewportSettings, m_objectLibrary, m_fpgaStreaming};
  const QList<double> fractions = {0.28, 0.46, 0.26};
  for (int i = 0; i < tools.size(); ++i) {
    auto *scroll = tools[i]->findChild<QScrollArea *>();
    if (scroll && scroll->widget() && scroll->widget()->layout())
      bottomHeight = qMax(bottomHeight, scroll->widget()->layout()->heightForWidth(
          qMax(110, int(windowW * fractions[i]) - 24)) + 34);
  }
  bottomHeight = qMin(bottomHeight, windowH / 3);
  resizeDocks({m_viewportSettingsDock}, {bottomHeight}, Qt::Vertical);
  resizeDocks(
      {m_viewportSettingsDock, m_objectLibraryDock, m_fpgaStreamingDock},
      {static_cast<int>(windowW * 0.28), static_cast<int>(windowW * 0.46),
       static_cast<int>(windowW * 0.26)},
      Qt::Horizontal);

  applyDefaultFloatingDockSizes();
  // После переноса кнопок по фактической ширине учитываем высоту заголовков
  // dock и viewport. Предварительная оценка по долям окна может обрезать строку.
  if (layout()) layout()->activate();
  {
    int required = 96;
    for (auto *dock : {m_viewportSettingsDock, m_objectLibraryDock, m_fpgaStreamingDock}) {
      auto *scroll = dock->findChild<QScrollArea *>();
      if (!dock->isVisible() || dock->isFloating() || !scroll || !scroll->widget()
          || !scroll->widget()->layout()) continue;
      required = qMax(required, scroll->widget()->layout()->heightForWidth(scroll->viewport()->width())
          + dock->height() - scroll->viewport()->height());
    }
    resizeDocks({m_viewportSettingsDock}, {qMin(required, height() / 3)}, Qt::Vertical);
    if (layout()) layout()->activate();
  }
}

void MainWindow::applyDefaultFloatingDockSizes() {
  const QRect availableGeometry = screen() ? screen()->availableGeometry()
                                           : QRect(0, 0, 1920, 1080);
  const QPoint anchor = frameGeometry().topLeft() + QPoint(80, 90);
  const QSize simulatorSize(kDefaultFpgaSimulatorDockWidth,
                            kDefaultFpgaSimulatorDockHeight);
  const QSize aircraftSize(kDefaultAircraftPositionDockWidth, kDefaultAircraftPositionDockHeight);
  const QPoint aircraftPosition =
      clampedDockPosition(availableGeometry, aircraftSize, anchor);
  QPoint simulatorPosition =
      aircraftPosition + QPoint(aircraftSize.width() + 28, 0);
  if (simulatorPosition.x() + simulatorSize.width() > availableGeometry.right()) {
    simulatorPosition = aircraftPosition + QPoint(48, 48);
  }
  simulatorPosition =
      clampedDockPosition(availableGeometry, simulatorSize, simulatorPosition);

  if (m_layersDock) {
    const QSize layersSize(kDefaultLayersDockWidth, kDefaultLayersDockHeight);
    m_layersDock->setFloating(true);
    m_layersDock->resize(layersSize);
    m_layersDock->move(clampedDockPosition(availableGeometry, layersSize, anchor));
    m_layersDock->hide();
  }

  if (m_fpgaSimulatorDock) {
    m_fpgaSimulatorDock->setFloating(true);
    m_fpgaSimulatorDock->resize(simulatorSize);
    m_fpgaSimulatorDock->move(simulatorPosition);
    m_fpgaSimulatorDock->hide();
  }

  if (m_aircraftPositionDock) {
    m_aircraftPositionDock->setFloating(true);
    m_aircraftPositionDock->resize(aircraftSize);
    m_aircraftPositionDock->move(aircraftPosition);
    m_aircraftPositionDock->hide();
  }
}

void MainWindow::createMenus() {
  auto *startFpga = createAction(tr("Запустить режимы ПЛИС"), QKeySequence("Ctrl+Return"), m_fpgaStreaming, SLOT(startStreaming()));
  startFpga->setShortcuts({QKeySequence("Ctrl+Return"), QKeySequence("Ctrl+Enter")});
  auto *stopFpga = createAction(tr("Остановить режимы ПЛИС"), QKeySequence("Ctrl+Shift+Return"), m_fpgaStreaming, SLOT(stopStreaming()));
  stopFpga->setShortcuts({QKeySequence("Ctrl+Shift+Return"), QKeySequence("Ctrl+Shift+Enter")});
  auto *binMode = createAction(tr("BIN dump"), QKeySequence("Ctrl+Alt+B"), m_fpgaStreaming, SLOT(toggleBinMode()));
  auto *simulatorMode = createAction(tr("Симулятор ПЛИС"), QKeySequence("Ctrl+Alt+F"), m_fpgaStreaming, SLOT(toggleSimulatorMode()));
  auto *uartMode = createAction(tr("UART"), QKeySequence("Ctrl+Alt+U"), m_fpgaStreaming, SLOT(toggleUartMode()));
  for (auto *action : {startFpga, stopFpga, binMode, simulatorMode, uartMode}) m_fpgaStreaming->addAction(action);
  auto *background = createAction(tr("Цвет фона"), QKeySequence("Ctrl+Alt+C"), m_viewportSettings, SLOT(onChangeBgColor()));
  m_viewportSettings->addAction(background);
  auto *autopilot = createAction(tr("Автопилот"), QKeySequence("Ctrl+Alt+A"), m_aircraftPosition, SLOT(toggleAutopilot()));
  m_aircraftPosition->addAction(autopilot);
  QMenu *fileMenu = menuBar()->addMenu("Файл");
  fileMenu->addAction(createAction("Создать", QKeySequence::New, this,
                                   SLOT(onNewProject())));
  fileMenu->addAction(
      createAction("Открыть", QKeySequence::Open, this, SLOT(onOpenFile())));
  fileMenu->addAction(
      createAction("Сохранить", QKeySequence::Save, this, SLOT(onSaveFile())));
  fileMenu->addAction(createAction("Сохранить как", QKeySequence::SaveAs,
                                   this, SLOT(onSaveFileAs())));
  fileMenu->addSeparator();
  fileMenu->addAction(
      createAction("Выход", QKeySequence::Quit, this, SLOT(close())));

  QMenu *editMenu = menuBar()->addMenu("Правка");
  editMenu->addAction(
      createAction("Отменить", QKeySequence::Undo, this, SLOT(undo())));
  editMenu->addAction(
      createAction("Повторить", QKeySequence::Redo, this, SLOT(redo())));
  editMenu->addSeparator();
  editMenu->addAction(createAction("Копировать", QKeySequence::Copy, this,
                                   SLOT(copySelectedObjects())));
  editMenu->addAction(createAction("Вставить", QKeySequence::Paste, this,
                                   SLOT(pasteObjects())));
  editMenu->addSeparator();
  editMenu->addAction(createAction("Сгруппировать", QKeySequence("Ctrl+G"),
                                   this, SLOT(groupSelectedObjects())));
  editMenu->addAction(createAction("Разгруппировать",
                                   QKeySequence("Ctrl+Shift+G"), this,
                                   SLOT(ungroupSelectedObjects())));
  auto *proportional = editMenu->addAction(tr("Сохранять пропорции при масштабировании"));
  proportional->setObjectName("ProportionalResizeAction");
  proportional->setCheckable(true); proportional->setShortcut(QKeySequence("Ctrl+Shift+P"));
  proportional->setToolTip(tr("Также можно удерживать Shift на ручке изменения размера."));
  connect(proportional, &QAction::toggled, m_viewport, &ViewportPanel::setProportionalResize);
  auto *steppedRotation = editMenu->addAction(tr("Поворот с шагом 15°"));
  steppedRotation->setObjectName("SteppedRotationAction");
  steppedRotation->setCheckable(true); steppedRotation->setShortcut(QKeySequence("Ctrl+Shift+R"));
  steppedRotation->setToolTip(tr("Shift при повороте — 15°, Ctrl — 90°."));
  connect(steppedRotation, &QAction::toggled, m_viewport, &ViewportPanel::setRotationSnapping);
  auto syncTransformModes = [proportional, steppedRotation]() {
    const auto &state = ProjectManager::instance()->editorViewState();
    const QSignalBlocker proportionalBlocker(proportional), rotationBlocker(steppedRotation);
    proportional->setChecked(state.proportionalResize);
    steppedRotation->setChecked(state.rotationSnapping);
  };
  connect(ProjectManager::instance(), &ProjectManager::editorViewStateChanged, this, syncTransformModes);
  syncTransformModes();
  editMenu->addAction(createAction(tr("Изменить прозрачность"), QKeySequence("Ctrl+Alt+T"), this, SLOT(editTransparency())));
  editMenu->addSeparator();

  auto addAlignAction = [this, editMenu](const QString &title,
                                         const QKeySequence &shortcut,
                                         int actionId) {
    QAction *action = editMenu->addAction(title);
    action->setShortcut(shortcut);
    action->setToolTip(QStringLiteral("%1 (%2)").arg(
        title, shortcut.toString(QKeySequence::NativeText)));
    connect(action, &QAction::triggered, this,
            [this, actionId]() { alignSelectedObject(actionId); });
    addAction(action);
    return action;
  };

  addAlignAction(QStringLiteral("Выровнять по левому краю"),
                 QKeySequence(QStringLiteral("Ctrl+Alt+Left")),
                 SelectionToolStrip::AlignLeft);
  addAlignAction(QStringLiteral("Выровнять по центру по горизонтали"),
                 QKeySequence(QStringLiteral("Ctrl+Alt+H")),
                 SelectionToolStrip::AlignHCenter);
  addAlignAction(QStringLiteral("Выровнять по правому краю"),
                 QKeySequence(QStringLiteral("Ctrl+Alt+Right")),
                 SelectionToolStrip::AlignRight);
  addAlignAction(QStringLiteral("Выровнять по верхнему краю"),
                 QKeySequence(QStringLiteral("Ctrl+Alt+Up")),
                 SelectionToolStrip::AlignTop);
  addAlignAction(QStringLiteral("Выровнять по центру по вертикали"),
                 QKeySequence(QStringLiteral("Ctrl+Alt+V")),
                 SelectionToolStrip::AlignVCenter);
  addAlignAction(QStringLiteral("Выровнять по нижнему краю"),
                 QKeySequence(QStringLiteral("Ctrl+Alt+Down")),
                 SelectionToolStrip::AlignBottom);
  editMenu->addSeparator();

  QAction *frontAction = editMenu->addAction("На передний план");
  frontAction->setShortcut(QKeySequence("Ctrl+]"));
  frontAction->setToolTip(
      QStringLiteral("На передний план (%1)")
          .arg(frontAction->shortcut().toString(QKeySequence::NativeText)));
  connect(frontAction, &QAction::triggered, this,
          [this]() { alignSelectedObject(SelectionToolStrip::SendToFront); });
  addAction(frontAction);

  QAction *backAction = editMenu->addAction("На задний план");
  backAction->setShortcut(QKeySequence("Ctrl+["));
  backAction->setToolTip(
      QStringLiteral("На задний план (%1)")
          .arg(backAction->shortcut().toString(QKeySequence::NativeText)));
  connect(backAction, &QAction::triggered, this,
          [this]() { alignSelectedObject(SelectionToolStrip::SendToBack); });
  addAction(backAction);

  QMenu *objectsMenu = menuBar()->addMenu("Объекты");
  auto addObjectAction = [this, objectsMenu](const QString &title,
                                             const QKeySequence &shortcut,
                                             const QString &typeName) {
    QAction *action = objectsMenu->addAction(title);
    action->setShortcut(shortcut);
    connect(action, &QAction::triggered, this,
            [this, typeName]() { createObjectOfType(typeName); });
  };

  for (const auto &descriptor :
       FpgaSchemaRegistry::instance()->editorObjectCatalog()) {
    if (!descriptor.creatableInMenu)
      continue;
    addObjectAction(descriptor.title,
                    QKeySequence(FpgaSchemaRegistry::instance()->creationShortcut(descriptor.typeName)),
                    descriptor.typeName);
  }

  for (bool rotating : {false, true}) {
    auto *action = objectsMenu->addAction(rotating ? "Добавить вращающееся изображение" : "Добавить статическое изображение");
    action->setIcon(QIcon(rotating ? ":/icons/icons/library/rotating-image.svg" : ":/icons/icons/library/static-image.svg"));
    action->setShortcut(QKeySequence(rotating ? "Ctrl+Shift+I" : "Ctrl+I"));
    connect(action, &QAction::triggered, this, [this, rotating]() { onImportImage(rotating); });
  }

  objectsMenu->addSeparator();
  auto *mergeStatic = createAction(tr("Объединить в статическое изображение"), QKeySequence("Ctrl+Alt+G"), this, SLOT(mergeSelectedStaticGroups()));
  mergeStatic->setObjectName("MergeStaticAction");
  mergeStatic->setIcon(QIcon(":/icons/icons/selection/merge-static.svg"));
  objectsMenu->addAction(mergeStatic);
  objectsMenu->addAction(createAction(tr("Проверить память ПЛИС"), QKeySequence("Ctrl+Alt+M"), this, SLOT(checkHardwareResources())));
  auto *exportConfiguration = createAction(tr("Экспорт конфигурации ПЛИС"), QKeySequence("Ctrl+Alt+E"), m_fpgaStreaming, SLOT(exportConfiguration()));
  exportConfiguration->setObjectName("ExportFpgaConfigurationAction");
  exportConfiguration->setIcon(QIcon(":/icons/icons/fpga/configuration.svg"));
  objectsMenu->addAction(exportConfiguration);
  m_fpgaStreaming->addAction(exportConfiguration);

  QMenu *viewMenu = menuBar()->addMenu("Вид");
  int dockShortcut = 1;
  for (auto *dock : {m_layersDock, m_objectListDock, m_objectPropertiesDock, m_objectLibraryDock,
                     m_viewportSettingsDock, m_fpgaStreamingDock, m_fpgaSimulatorDock, m_aircraftPositionDock, m_staticImageEditorDock}) {
    auto *action = dock->toggleViewAction();
    action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+%1").arg(dockShortcut++)));
    action->setToolTip(QStringLiteral("%1 (%2)").arg(action->text(), action->shortcut().toString(QKeySequence::NativeText)));
    viewMenu->addAction(action);
    addAction(action);
  }
  viewMenu->addSeparator();

  QAction *resetViewAction = viewMenu->addAction("Сбросить масштаб");
  resetViewAction->setShortcut(QKeySequence("Ctrl+0"));
  resetViewAction->setToolTip(
      QStringLiteral("Сбросить масштаб (%1)")
          .arg(resetViewAction->shortcut().toString(QKeySequence::NativeText)));
  connect(resetViewAction, &QAction::triggered, m_viewport,
          &ViewportPanel::resetView);

  QAction *showGridAction = viewMenu->addAction("Показать сетку (вкл/выкл)");
  showGridAction->setShortcut(QKeySequence("Shift+V"));
  showGridAction->setToolTip(
      QStringLiteral("Показать сетку (%1)")
          .arg(showGridAction->shortcut().toString(QKeySequence::NativeText)));
  connect(showGridAction, &QAction::triggered, this, []() {
    ProjectManager::instance()->setShowGrid(
        !ProjectManager::instance()->showGrid());
  });

  QAction *deleteAction = new QAction("Удалить объект", this);
  deleteAction->setShortcuts(
      {QKeySequence::Delete, QKeySequence(Qt::Key_Backspace)});
  deleteAction->setToolTip(
      QStringLiteral("Удалить объект (Delete / Backspace)"));
  connect(deleteAction, &QAction::triggered, this,
          &MainWindow::deleteSelectedObject);
  addAction(deleteAction);

  QAction *snapGridAction = viewMenu->addAction("Привязка к сетке (вкл/выкл)");
  snapGridAction->setShortcut(QKeySequence("Shift+G"));
  snapGridAction->setToolTip(
      QStringLiteral("Привязка к сетке (%1)")
          .arg(snapGridAction->shortcut().toString(QKeySequence::NativeText)));
  connect(snapGridAction, &QAction::triggered, this, []() {
    ProjectManager::instance()->setSnapToGrid(
        !ProjectManager::instance()->snapToGrid());
  });

  QAction *snapCanvasAction =
      viewMenu->addAction("Привязка к экрану (вкл/выкл)");
  snapCanvasAction->setShortcut(QKeySequence("Shift+C"));
  snapCanvasAction->setToolTip(QStringLiteral("Привязка к экрану (%1)")
                                   .arg(snapCanvasAction->shortcut().toString(
                                       QKeySequence::NativeText)));
  connect(snapCanvasAction, &QAction::triggered, this, []() {
    ProjectManager::instance()->setSnapToCanvas(
        !ProjectManager::instance()->snapToCanvas());
  });

  QAction *snapObjectsAction =
      viewMenu->addAction("Привязка к объектам (вкл/выкл)");
  snapObjectsAction->setShortcut(QKeySequence("Shift+O"));
  snapObjectsAction->setToolTip(QStringLiteral("Привязка к объектам (%1)")
                                    .arg(snapObjectsAction->shortcut().toString(
                                        QKeySequence::NativeText)));
  connect(snapObjectsAction, &QAction::triggered, this, []() {
    ProjectManager::instance()->setSnapToObjects(
        !ProjectManager::instance()->snapToObjects());
  });

  QMenu *settingsMenu = menuBar()->addMenu("Настройки");
  settingsMenu->addAction(createAction("Параметры", QKeySequence("Ctrl+,"),
                                       this, SLOT(openSettings())));
}

void MainWindow::connectSignals() {
  connect(m_staticImageEditorDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
    if (visible) m_staticImageEditor->setSelectedObjects(m_viewport->getSelectedIndexes());
  });
  connect(m_staticImageEditor, &StaticImageEditorPanel::editingStateChanged, this, [this] {
    m_objectList->refreshList(); m_viewport->update();
    m_objectProperties->clearProperties();
    m_objectProperties->showSelectedObjects(m_viewport->getSelectedIndexes());
  });
  connect(m_staticImageEditor, &StaticImageEditorPanel::objectApplied, this, [this](int index) {
    m_viewport->setSelectedIndexes({index}); m_objectList->selectRows({index}); handleSelectionChanged({index});
  });
  connect(ProjectManager::instance(), &ProjectManager::projectChanged, this, [this] {
    m_staticImageEditor->setSelectedObjects(m_viewport->getSelectedIndexes());
  });
  connect(m_objectList, &ObjectListPanel::selectionChanged, m_viewport,
          &ViewportPanel::setSelectedIndexes);
  connect(m_objectList, &ObjectListPanel::selectionChanged, this,
          &MainWindow::handleSelectionChanged);

  connect(m_viewport, &ViewportPanel::selectionChanged, m_objectList,
          &ObjectListPanel::selectRows);
  connect(m_viewport, &ViewportPanel::selectionChanged, this,
          &MainWindow::handleSelectionChanged);

  connect(ProjectManager::instance(), &ProjectManager::projectLoaded, this,
          &MainWindow::updateWindowTitle);
  connect(ProjectManager::instance(), &ProjectManager::projectLoaded,
          m_objectProperties, &ObjectPropertiesPanel::clearProperties);
  connect(ProjectManager::instance(), &ProjectManager::projectLoaded, this,
          [this]() {
            m_viewport->setSelectedIndexes({});
            m_objectList->selectRows({});
            setSelectionState(false);
            updateCommandState();
            updateAircraftPositionAvailability();
          });
  connect(ProjectManager::instance(), &ProjectManager::projectChanged, this, [this]() {
    if (!ProjectManager::instance()->isAircraftStateChange()) m_objectList->refreshList();
  });
  connect(ProjectManager::instance(), &ProjectManager::projectChanged,
          m_viewport, QOverload<>::of(&QWidget::update));
  connect(ProjectManager::instance(), &ProjectManager::projectChanged, this,
          &MainWindow::updateCommandState);
  connect(ProjectManager::instance(), &ProjectManager::projectChanged, this,
          &MainWindow::updateAircraftPositionAvailability);

  connect(m_objectProperties, &ObjectPropertiesPanel::propertyChanged,
          m_viewport, QOverload<>::of(&QWidget::update));
  connect(m_viewport, &ViewportPanel::objectChanged, this, [this]() {
    const QList<int> indexes = m_viewport->getSelectedIndexes();
    m_objectProperties->showSelectedObjects(indexes);
  });

  connect(m_objectLibrary, &ObjectLibraryPanel::objectRequested, this,
          &MainWindow::createObjectOfType);
  connect(m_objectLibrary, &ObjectLibraryPanel::imageImportRequested, this,
          &MainWindow::onImportImage);
  connect(m_selectionToolStrip, &SelectionToolStrip::alignRequested, this,
          &MainWindow::alignSelectedObject);
  connect(m_selectionToolStrip, &SelectionToolStrip::undoRequested, this,
          &MainWindow::undo);
  connect(m_selectionToolStrip, &SelectionToolStrip::redoRequested, this,
          &MainWindow::redo);
  connect(m_selectionToolStrip, &SelectionToolStrip::copyRequested, this,
          &MainWindow::copySelectedObjects);
  connect(m_selectionToolStrip, &SelectionToolStrip::pasteRequested, this,
          &MainWindow::pasteObjects);
  connect(m_selectionToolStrip, &SelectionToolStrip::deleteRequested, this,
          &MainWindow::deleteSelectedObject);
  connect(m_selectionToolStrip, &SelectionToolStrip::groupRequested, this,
          &MainWindow::groupSelectedObjects);
  connect(m_selectionToolStrip, &SelectionToolStrip::ungroupRequested, this,
          &MainWindow::ungroupSelectedObjects);
  connect(m_selectionToolStrip, &SelectionToolStrip::mergeStaticRequested, this,
          &MainWindow::mergeSelectedStaticGroups);
  connect(m_selectionToolStrip, &SelectionToolStrip::symmetryRequested, this,
          &MainWindow::createSymmetry);
  connect(m_viewport, &ViewportPanel::imageDropped, this,
          [this](const QString &fileName) {
            const int index =
                ProjectManager::instance()->importImage(fileName);
            if (index < 0)
              return;

            m_objectList->refreshList();
            m_objectList->selectRows({index});
            m_viewport->setSelectedIndexes({index});
            m_objectProperties->showObjectProperties(index);
            setSelectionState(true);
            m_viewport->update();
          });

  connect(m_viewport, &ViewportPanel::objectDropped, this,
          &MainWindow::createObjectAtPosition);

  connect(m_fpgaStreaming, &FpgaStreamingPanel::simulatorLaunchRequested, this,
          [this]() {
            m_fpgaSimulatorDock->show();
            m_fpgaSimulatorDock->raise();
          });
  connect(m_fpgaStreaming, &FpgaStreamingPanel::simulatorBundleReady,
          m_fpgaSimulator, &FpgaSimulatorPanel::loadBundle);
  connect(m_fpgaStreaming, &FpgaStreamingPanel::simulationActiveChanged, this,
          [this](bool active) {
            m_fpgaSimulatorLiveActive = active;
            if (m_fpgaSimulator)
              m_fpgaSimulator->setSimulationActive(active);
            if (!active) {
              m_fpgaSimulatorUpdateTimer->stop();
              return;
            }
            scheduleFpgaSimulatorUpdate();
          });
  connect(m_fpgaSimulatorUpdateTimer, &QTimer::timeout, this,
          &MainWindow::updateFpgaSimulatorNow);
  connect(ProjectManager::instance(), &ProjectManager::projectChanged, this,
          &MainWindow::scheduleFpgaSimulatorUpdate);
  connect(m_viewport, &ViewportPanel::objectChanged, this,
          &MainWindow::scheduleFpgaSimulatorUpdate);

  updateAircraftPositionAvailability();
}

void MainWindow::closeEvent(QCloseEvent *event) {
  saveLayoutSettings();
  QMainWindow::closeEvent(event);
}

void MainWindow::saveLayoutSettings() {
  auto settings = ApplicationSettings::create();
  settings.setValue("windowGeometry", saveGeometry());
  settings.setValue("windowState", saveState());
}

void MainWindow::restoreLayoutSettings() {
  auto settings = ApplicationSettings::create();
  if (settings.contains("windowGeometry")) {
    restoreGeometry(settings.value("windowGeometry").toByteArray());
    if (!restoreState(settings.value("windowState").toByteArray())) {
      settings.remove("windowGeometry");
      settings.remove("windowState");
    }
  }
  // Один раз обновляем ширину старого плавающего окна, затем сохраняем ручную настройку.
  if (settings.value("layersPanelLayoutVersion", 0).toInt() < 2) {
    if (m_layersDock->isFloating() && m_layersDock->width() < kDefaultLayersDockWidth)
      m_layersDock->resize(kDefaultLayersDockWidth, m_layersDock->height());
    settings.setValue("layersPanelLayoutVersion", 2);
  }
  if (settings.value("staticEditorLayoutVersion", 0).toInt() < 1) {
    if (m_staticImageEditorDock->isFloating()) {
      const QRect available = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1080);
      m_staticImageEditorDock->resize(
          qMin(qMax(m_staticImageEditorDock->width(), kDefaultStaticEditorDockWidth), available.width() - 32),
          qMin(qMax(m_staticImageEditorDock->height(), kDefaultStaticEditorDockHeight), available.height() - 48));
      m_staticImageEditorDock->move(clampedDockPosition(available, m_staticImageEditorDock->size(), m_staticImageEditorDock->pos()));
    }
    settings.setValue("staticEditorLayoutVersion", 1);
  }
}

void MainWindow::resetToDefaultLayout() {
  auto settings = ApplicationSettings::create();
  settings.remove("windowGeometry");
  settings.remove("windowState");

  addDockWidget(Qt::RightDockWidgetArea, m_objectListDock);
  addDockWidget(Qt::RightDockWidgetArea, m_objectPropertiesDock);
  splitDockWidget(m_objectListDock, m_objectPropertiesDock, Qt::Vertical);

  addDockWidget(Qt::BottomDockWidgetArea, m_viewportSettingsDock);
  addDockWidget(Qt::BottomDockWidgetArea, m_objectLibraryDock);
  addDockWidget(Qt::BottomDockWidgetArea, m_fpgaStreamingDock);
  splitDockWidget(m_viewportSettingsDock, m_objectLibraryDock, Qt::Horizontal);
  splitDockWidget(m_objectLibraryDock, m_fpgaStreamingDock, Qt::Horizontal);
  m_fpgaSimulatorDock->setFloating(false);
  addDockWidget(Qt::BottomDockWidgetArea, m_fpgaSimulatorDock);
  m_aircraftPositionDock->setFloating(false);
  addDockWidget(Qt::BottomDockWidgetArea, m_aircraftPositionDock);

  m_objectListDock->show();
  m_objectPropertiesDock->show();
  m_viewportSettingsDock->show();
  m_objectLibraryDock->show();
  m_fpgaStreamingDock->show();

  showMaximized();
  setupDockSizes();
}

void MainWindow::scheduleFpgaSimulatorUpdate() {
  // Программный симулятор не отрисовывает аппаратный слой рельефа.
  if (ProjectManager::instance()->isAircraftStateChange()) return;
  if (!m_fpgaSimulatorLiveActive || !m_fpgaSimulatorDock ||
      !m_fpgaSimulatorDock->isVisible())
    return;

  m_fpgaSimulatorUpdateTimer->start();
}

void MainWindow::updateFpgaSimulatorNow() {
  if (!m_fpgaSimulatorLiveActive || !m_fpgaSimulator ||
      !m_fpgaSimulatorDock->isVisible())
    return;

  QString error;
  FpgaPacketBundle bundle =
      FpgaProjectPacketBuilder::buildCurrentProject(&error);
  if (error.isEmpty() && bundle.document.isValid())
    m_fpgaSimulator->loadBundle(bundle);
}

void MainWindow::updateAircraftPositionAvailability() {
  if (!m_aircraftPosition)
    return;

  m_aircraftPosition->setThreeDViewAvailable(
      ProjectManager::instance()->hasThreeDViewObject());
}

void MainWindow::createObjectOfType(const QString &typeName) {
  const int groupId = selectedGroupId();
  auto *project = ProjectManager::instance();
  const int index = project->addObject(typeName);
  if (index < 0)
    return;
  if (groupId >= 0 && typeName != QStringLiteral("layer3d"))
    project->addObjectToGroup(groupId, index, false);

  m_objectList->refreshList();
  m_objectList->selectRows({index});
  m_viewport->setSelectedIndexes({index});
  m_objectProperties->showObjectProperties(index);
  setSelectionState(true);
  m_viewport->update();
}

void MainWindow::createObjectAtPosition(const QString &typeName,
                                        const QPointF &pos) {
  const int groupId = selectedGroupId();
  auto *project = ProjectManager::instance();
  const int index = project->addObject(typeName, pos.x(), pos.y());
  if (index < 0)
    return;
  if (groupId >= 0 && typeName != QStringLiteral("layer3d"))
    project->addObjectToGroup(groupId, index, false);

  m_objectList->refreshList();
  m_objectList->selectRows({index});
  m_viewport->setSelectedIndexes({index});
  m_objectProperties->showObjectProperties(index);
  setSelectionState(true);
  m_viewport->update();
}

void MainWindow::deleteSelectedObject() {
  QList<int> indexes = m_viewport->getSelectedIndexes();
  if (indexes.isEmpty())
    return;

  if (!ProjectManager::instance()->removeObjects(indexes))
    return;

  m_objectList->refreshList();
  m_objectList->selectRows({});
  m_viewport->setSelectedIndexes({});
  m_objectProperties->clearProperties();
  setSelectionState(false);
  m_viewport->update();
}

void MainWindow::undo() {
  if (!ProjectManager::instance()->undo())
    return;

  m_objectList->selectRows({});
  m_viewport->setSelectedIndexes({});
  m_objectProperties->clearProperties();
  setSelectionState(false);
  updateCommandState();
}

void MainWindow::redo() {
  if (!ProjectManager::instance()->redo())
    return;

  m_objectList->selectRows({});
  m_viewport->setSelectedIndexes({});
  m_objectProperties->clearProperties();
  setSelectionState(false);
  updateCommandState();
}

void MainWindow::copySelectedObjects() {
  const QList<int> indexes = m_viewport->getSelectedIndexes();
  if (indexes.isEmpty())
    return;

  ProjectManager::instance()->copyObjects(indexes);
  updateCommandState();
}

void MainWindow::pasteObjects() {
  const QList<int> pastedIndexes = ProjectManager::instance()->pasteObjects(m_viewport->pastePosition());
  if (pastedIndexes.isEmpty())
    return;

  m_objectList->refreshList();
  m_objectList->selectRows(pastedIndexes);
  m_viewport->setSelectedIndexes(pastedIndexes);
  m_viewport->setFocus(Qt::ShortcutFocusReason);
  handleSelectionChanged(pastedIndexes);
  m_viewport->update();
  updateCommandState();
}

void MainWindow::createSymmetry(Qt::Orientation orientation) {
  auto *project = ProjectManager::instance();
  QList<QSharedPointer<BaseObject>> sources;
  const auto selection = m_viewport->getSelectedIndexes();
  for (int index : selection) sources.append(project->getObjectAt(index));
  if (project->createSymmetry(selection, orientation).isEmpty()) return;
  QList<int> indexes;
  for (const auto &source : sources) indexes.append(project->getObjects().indexOf(source));
  m_objectList->refreshList();
  m_objectList->selectRows(indexes);
  m_viewport->setSelectedIndexes(indexes);
  handleSelectionChanged(indexes);
  m_viewport->setFocus(Qt::ShortcutFocusReason);
  m_viewport->update();
}

bool MainWindow::configureFontExportAlphabets() {
  auto *project = ProjectManager::instance();
  QMap<QString, FontExportDialogEntry> entriesByKey;
  QMap<QString, QList<TextObject *>> textsByKey;

  for (const auto &object : project->getObjects()) {
    auto *text = dynamic_cast<TextObject *>(object.data());
    if (!text || !text->isExportEnabled() || text->hasFontAtlas())
      continue;

    const QString key = fontExportKey(text->fontFamily, text->pixelSize);
    FontExportDialogEntry entry = entriesByKey.value(key);
    if (entry.fontFamily.isEmpty()) {
      entry.fontFamily = text->fontFamily;
      entry.pixelSize = text->pixelSize;
    }

    entry.textCount += 1;
    if (!entry.sampleText.contains(text->text)) {
      if (!entry.sampleText.isEmpty())
        entry.sampleText.append(QStringLiteral("; "));
      entry.sampleText.append(text->text);
    }

    const QStringList detectedGroups =
        detectedAlphabetGroups(text->exportCharacters());
    for (const QString &group : detectedGroups) {
      if (!entry.alphabetGroups.contains(group))
        entry.alphabetGroups.append(group);
    }

    entriesByKey.insert(key, entry);
    textsByKey[key].append(text);
  }

  if (entriesByKey.isEmpty())
    return true;

  QList<FontExportDialogEntry> entries;
  for (auto it = entriesByKey.constBegin(); it != entriesByKey.constEnd(); ++it)
    entries.append(it.value());

  FontExportDialog dialog(entries, this);
  if (dialog.exec() != QDialog::Accepted)
    return false;

  for (const FontExportDialogEntry &entry : dialog.entries()) {
    const QString key = fontExportKey(entry.fontFamily, entry.pixelSize);
    for (TextObject *text : textsByKey.value(key))
      text->exportAlphabetGroups = entry.alphabetGroups;
  }

  return true;
}

void MainWindow::groupSelectedObjects() {
  const QList<int> indexes = m_viewport->getSelectedIndexes();
  if (indexes.size() < 2)
    return;

  auto *project = ProjectManager::instance();
  const int groupId = project->groupObjects(indexes);
  if (groupId < 0)
    return;

  const QList<int> groupMembers = project->groupMembers(groupId);
  m_objectList->refreshList();
  m_objectList->selectRows(groupMembers);
  m_viewport->setSelectedIndexes(groupMembers);
  handleSelectionChanged(groupMembers);
  m_viewport->update();
}

void MainWindow::mergeSelectedStaticGroups() {
  QString error;
  const int index = ProjectManager::instance()->mergeStaticGroups(m_viewport->getSelectedIndexes(), &error);
  if (index < 0) {
    QMessageBox::warning(this, tr("Объединение статических объектов"), error);
    return;
  }
  m_objectList->refreshList();
  m_objectList->selectRows({index});
  m_viewport->setSelectedIndexes({index});
  handleSelectionChanged({index});
  m_viewport->update();
}

void MainWindow::checkHardwareResources() {
  QStringList messages;
  bool hasErrors = false;
  bool hasText = false;
  for (const auto &object : ProjectManager::instance()->getObjects()) {
    if (!object->isExportEnabled()) continue;
    hasText |= object->getTypeName() == "text";
    const auto report = FpgaResourceLimits::inspect(*object);
    hasErrors |= !report.errors.isEmpty();
    if (!report.messages().isEmpty())
      messages.append((object->customName().isEmpty() ? object->getDisplayName() : object->customName()) + ":\n" + report.messages().join('\n'));
  }
  if (hasText && !hasErrors) {
    QString error;
    const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error);
    if (error.isEmpty()) messages += bundle.document.warnings;
    else messages.append(error);
  }
  if (messages.isEmpty())
    QMessageBox::information(this, tr("Память ПЛИС"), tr("Растровые объекты укладываются в ограничения памяти и параметров."));
  else
    QMessageBox::warning(this, tr("Ограничения ПЛИС"), messages.join("\n\n"));
}

void MainWindow::editTransparency() {
  const auto indexes = m_viewport->getSelectedIndexes();
  if (indexes.size() != 1 || !dynamic_cast<RectangleObject *>(ProjectManager::instance()->getObjectAt(indexes.first()).data())) return;
  m_objectPropertiesDock->show(); m_objectPropertiesDock->raise();
  m_objectProperties->showObjectProperties(indexes.first());
  m_objectProperties->focusTransparency();
}

void MainWindow::ungroupSelectedObjects() {
  const QList<int> indexes = m_viewport->getSelectedIndexes();
  if (indexes.isEmpty())
    return;

  if (!ProjectManager::instance()->ungroupObjects(indexes))
    return;

  m_objectList->refreshList();
  m_objectList->selectRows(indexes);
  m_viewport->setSelectedIndexes(indexes);
  handleSelectionChanged(indexes);
  m_viewport->update();
}

void MainWindow::alignSelectedObject(int actionId) {
  const QList<int> indexes = m_viewport->getSelectedIndexes();
  if (indexes.isEmpty())
    return;

  if (actionId == SelectionToolStrip::SendToFront ||
      actionId == SelectionToolStrip::SendToBack) {
    auto *project = ProjectManager::instance();
    const bool ok = actionId == SelectionToolStrip::SendToFront
                        ? project->sendObjectsToFront(indexes)
                        : project->sendObjectsToBack(indexes);
    if (!ok)
      return;

    QList<int> newIndexes;
    if (actionId == SelectionToolStrip::SendToFront) {
      for (int i = 0; i < indexes.size(); ++i)
        newIndexes.append(i);
    } else {
      const int first = project->getObjectCount() - indexes.size();
      for (int i = 0; i < indexes.size(); ++i)
        newIndexes.append(first + i);
    }
    m_objectList->refreshList();
    m_objectList->selectRows(newIndexes);
    m_viewport->setSelectedIndexes(newIndexes);
    handleSelectionChanged(newIndexes);
    return;
  }

  ObjectAlignment alignment = ObjectAlignment::Left;
  switch (actionId) {
  case SelectionToolStrip::AlignTop:
    alignment = ObjectAlignment::Top;
    break;
  case SelectionToolStrip::AlignVCenter:
    alignment = ObjectAlignment::VCenter;
    break;
  case SelectionToolStrip::AlignBottom:
    alignment = ObjectAlignment::Bottom;
    break;
  case SelectionToolStrip::AlignLeft:
    alignment = ObjectAlignment::Left;
    break;
  case SelectionToolStrip::AlignHCenter:
    alignment = ObjectAlignment::HCenter;
    break;
  case SelectionToolStrip::AlignRight:
    alignment = ObjectAlignment::Right;
    break;
  default:
    break;
  }

  if (indexes.size() == 1) {
    const int index = indexes.first();
    if (!ProjectManager::instance()->alignObject(index, alignment))
      return;
    m_objectProperties->showObjectProperties(index);
    m_viewport->update();
    return;
  }

  auto *project = ProjectManager::instance();

  // AlignUnit - объект или целая редакторская группа, участвующие в выравнивании.
  struct AlignUnit {
    QList<int> members;
    QRectF bounds;
  };

  QList<AlignUnit> units;
  QSet<int> selectedSet(indexes.begin(), indexes.end());
  QSet<int> consumed;
  auto unitBounds = [project](const QList<int> &members) {
    QRectF bounds;
    bool hasBounds = false;
    for (int index : members) {
      const auto object = project->getObjectAt(index);
      if (!object || !object->canMove())
        continue;
      bounds = hasBounds ? bounds.united(object->getBoundingRect())
                         : object->getBoundingRect();
      hasBounds = true;
    }
    return hasBounds ? bounds : QRectF();
  };

  for (const auto &group : project->objectGroups()) {
    bool complete = !group.members.isEmpty();
    for (int member : group.members) {
      if (!selectedSet.contains(member)) {
        complete = false;
        break;
      }
    }
    if (!complete)
      continue;

    const QRectF bounds = unitBounds(group.members);
    if (!bounds.isEmpty()) {
      units.append({group.members, bounds});
      for (int member : group.members)
        consumed.insert(member);
    }
  }

  for (int index : indexes) {
    if (consumed.contains(index))
      continue;
    const auto object = project->getObjectAt(index);
    if (!object || !object->canMove())
      continue;
    const QRectF bounds = object->getBoundingRect();
    if (!bounds.isEmpty())
      units.append({QList<int>{index}, bounds});
  }

  QRectF bounds;
  bool hasBounds = false;
  for (const AlignUnit &unit : units) {
    bounds = hasBounds ? bounds.united(unit.bounds) : unit.bounds;
    hasBounds = true;
  }

  if (!hasBounds || bounds.isEmpty())
    return;

  // MoveDelta - индекс объекта и запланированное смещение при выравнивании.
  struct MoveDelta {
    int index = -1;
    QPointF delta;
  };

  QList<MoveDelta> deltas;
  const bool alignToCanvas = units.size() == 1;
  for (const AlignUnit &unit : units) {
    const QRectF objectBounds = unit.bounds;
    QPointF delta;
    switch (alignment) {
    case ObjectAlignment::Left:
      delta.setX((alignToCanvas ? 0.0 : bounds.left()) - objectBounds.left());
      break;
    case ObjectAlignment::HCenter:
      delta.setX((alignToCanvas ? project->getCanvasWidth() / 2.0
                                : bounds.center().x()) -
                 objectBounds.center().x());
      break;
    case ObjectAlignment::Right:
      delta.setX((alignToCanvas ? project->getCanvasWidth() : bounds.right()) -
                 objectBounds.right());
      break;
    case ObjectAlignment::Top:
      delta.setY((alignToCanvas ? 0.0 : bounds.top()) - objectBounds.top());
      break;
    case ObjectAlignment::VCenter:
      delta.setY((alignToCanvas ? project->getCanvasHeight() / 2.0
                                : bounds.center().y()) -
                 objectBounds.center().y());
      break;
    case ObjectAlignment::Bottom:
      delta.setY(
          (alignToCanvas ? project->getCanvasHeight() : bounds.bottom()) -
          objectBounds.bottom());
      break;
    }

    delta = project->constrainSymmetryMove(unit.members, delta);
    if (!qFuzzyIsNull(delta.x()) || !qFuzzyIsNull(delta.y())) {
      for (int index : unit.members)
        if (project->getObjectAt(index)->canMove()) deltas.append({index, delta});
    }
  }

  if (deltas.isEmpty())
    return;

  project->recordObjectEdit();
  for (const MoveDelta &move : deltas) {
    const auto object = project->getObjectAt(move.index);
    if (object)
      object->moveBy(move.delta.x(), move.delta.y());
  }
  project->finishObjectEdit(tr("Выполнено выравнивание объектов"));
  m_objectProperties->showSelectedObjects(m_viewport->getSelectedIndexes());
  m_viewport->update();
}

void MainWindow::handleSelectionChanged(const QList<int> &indexes) {
  m_objectProperties->showSelectedObjects(indexes);
  m_staticImageEditor->setSelectedObjects(indexes);

  setSelectionState(!indexes.isEmpty());
}

void MainWindow::setSelectionState(bool active) {
  if (m_selectionToolStrip) {
    m_selectionToolStrip->setSelectionActive(active);
  }
  updateCommandState();
}

void MainWindow::updateCommandState() {
  if (!m_selectionToolStrip)
    return;

  auto *project = ProjectManager::instance();
  m_selectionToolStrip->setHistoryAvailable(project->canUndo(),
                                            project->canRedo());
  m_selectionToolStrip->setPasteAvailable(project->canPasteObjects());
  const auto selection = m_viewport->getSelectedIndexes();
  m_selectionToolStrip->setSymmetryAvailable(project->canCreateSymmetry(selection));
  m_selectionToolStrip->setCopyAvailable(!selection.isEmpty() && std::none_of(selection.cbegin(), selection.cend(),
      [project](int index) { return project->isSymmetryCopy(index); }));
}

int MainWindow::selectedGroupId() const {
  if (!m_viewport)
    return -1;

  QList<int> selected = m_viewport->getSelectedIndexes();
  if (selected.size() < 2)
    return -1;
  std::sort(selected.begin(), selected.end());

  auto *project = ProjectManager::instance();
  for (const auto &group : project->objectGroups()) {
    QList<int> members = group.members;
    std::sort(members.begin(), members.end());
    if (members == selected)
      return group.id;
  }

  return -1;
}

QAction *MainWindow::createAction(const QString &text,
                                  const QKeySequence &shortcut,
                                  const QObject *receiver, const char *member) {
  QAction *action = new QAction(text, this);
  action->setShortcut(shortcut);
  if (!shortcut.isEmpty())
    action->setToolTip(QStringLiteral("%1 (%2)").arg(
        text, shortcut.toString(QKeySequence::NativeText)));
  connect(action, SIGNAL(triggered()), receiver, member);
  addAction(action);
  return action;
}
