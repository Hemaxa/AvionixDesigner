// ProtocolTests - сравнение формата ПЛИС, движения, клавиш, компоновки и UART-сеанса.
#include "AircraftPositionPanel.h"
#include "LayersPanel.h"
#include "ApplicationLanguage.h"
#include "EditorWorkspacePanel.h"
#include "ViewportPanel.h"
#include "ObjectSnapper.h"
#include "ObjectCloner.h"
#include "ImageObject.h"
#include "RotationObject.h"
#include "StaticGroupObject.h"
#include "OptimizedStaticImageObject.h"
#include "StaticImageEditorPanel.h"
#include "StaticImageCanvas.h"
#include "editor/StaticImageDocument.h"
#include "TextObject.h"
#include "text/TextLayout.h"
#include "text/FontRasterizer.h"
#include <QScopeGuard>
#include "fpga/compiler/FpgaSceneCompiler.h"
#include "fpga/compiler/FpgaScalePlaceholder.h"
#include "fpga/compiler/FpgaResourceLimits.h"
#include "fpga/simulator/FpgaSimulator.h"
#include "fpga/transport/FpgaPacketDump.h"
#include "RectangleObject.h"
#include "DashedLineObject.h"
#include "RibbonScaleObject.h"
#include "PitchScaleObject.h"
#include "BankScaleObject.h"
#include "CompassScaleObject.h"
#include "EngineScaleObject.h"
#include "windows/StaticPackingDialog.h"
#include <QDialogButtonBox>
#include <QCheckBox>
#include "fpga/model/CompassScaleFormat.h"
#include "CanvasGeometry.h"
#include "fpga/model/PitchScaleFormat.h"
#include "fpga/model/SpeedScaleFormat.h"
#include "AviaHorizonObject.h"
#include "fpga/FpgaProjectPacketBuilder.h"
#include <QColorDialog>
#include <QWheelEvent>
#include <QElapsedTimer>
#include <QPointer>
#include <QSlider>
#include <QMenuBar>
#include <QMenu>
#include <QMessageBox>
#include "fpga/config/FpgaPipelineConfig.h"
#include "AppearanceManager.h"
#include "FpgaScreenWidget.h"
#include "ApplicationSettings.h"
#include "ExpressionSpinBox.h"
#include "ObjectReflection.h"
#include "EditorGestures.h"
#include <QCursor>
#include "FlowLayout.h"
#include "BitParser.h"
#include "FpgaSchemaRegistry.h"
#include <QDomDocument>
#include "ProjectManager.h"
#include "ProjectXmlFile.h"
#include "ThreeDViewObject.h"
#include "ObjectLibraryPanel.h"
#include "ObjectListPanel.h"
#include "ObjectPropertiesPanel.h"
#include "FpgaSimulatorPanel.h"
#include "ViewportSettingsPanel.h"
#include "FpgaStreamingPanel.h"
#include "SelectionToolStrip.h"
#include "SettingsWindow.h"
#include "FontExportDialog.h"
#include "NewProjectDialog.h"
#include "MainWindow.h"
#include "fpga/model/Layer3dFormat.h"
#include "fpga/packets/FpgaPacketCompiler.h"
#include "fpga/packets/FpgaPacketFramer.h"
#include "fpga/transport/FpgaUartTransport.h"
#include <QDoubleSpinBox>
#include <QDialogButtonBox>
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLayout>
#include <QFormLayout>
#include <QHeaderView>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTimer>
#include <QDockWidget>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStyleOptionSpinBox>
#include <QSlider>
#include <QTableWidget>
#include <QMouseEvent>
#include <QAction>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <chrono>
#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <unistd.h>
#ifdef Q_OS_MACOS
#include <util.h>
#else
#include <pty.h>
#endif
#endif

#ifdef Q_OS_UNIX
// PtyCapture - перехват байтов виртуального последовательного порта в проверках UART.
struct PtyCapture {
    int master=-1,slave=-1;
    char name[256]{};
    std::atomic<bool> done{false};
    std::mutex mutex;
    QByteArray bytes;
    std::thread reader;
    PtyCapture() {
        if(openpty(&master,&slave,name,nullptr,nullptr)) return;
        ::close(slave); slave=-1;
        fcntl(master,F_SETFL,fcntl(master,F_GETFL)|O_NONBLOCK);
        reader=std::thread([this](){
            char buffer[4096];
            while(!done) {
                const auto count=::read(master,buffer,sizeof(buffer));
                if(count>0) { const std::lock_guard<std::mutex> lock(mutex); bytes.append(buffer,count); }
                else std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
    }
    QByteArray data() { const std::lock_guard<std::mutex> lock(mutex); return bytes; }
    ~PtyCapture() { done=true;if(reader.joinable()) reader.join();if(master>=0)::close(master); }
};
#endif

namespace {
QString testInit(const QString &type, const QMap<QString, quint32> &values)
{
    const auto schema = FpgaSchemaRegistry::instance()->buildSchema(type);
    QString hex(38, '0');
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        const auto info = schema.value(it.key());
        BitParser::inject(hex, info.offset, info.size, it.value());
    }
    return hex;
}

QDomDocument textFixture(const QString &text = QStringLiteral("AVA A"), int x = 10, int y = 20)
{
    QDomDocument doc;
    auto root = doc.createElement("project");
    root.setAttribute("width", 80); root.setAttribute("height", 50); root.setAttribute("bgcolor", "#203040");
    doc.appendChild(root);
    auto params = doc.createElement("parameters"); root.appendChild(params);
    for (const auto &type : {"font", "text", "rectangle"}) {
        auto schema = doc.createElement(type); params.appendChild(schema);
        for (const auto &definition : FpgaSchemaRegistry::instance()->fieldsForSchema(type)) {
            auto field = doc.createElement(definition.name);
            field.setAttribute("offset", definition.offset); field.setAttribute("size", definition.size);
            schema.appendChild(field);
        }
    }
    auto objects = doc.createElement("objects"); root.appendChild(objects);
    auto font = doc.createElement("font"); font.setAttribute("index", 0); font.setAttribute("name", "Synthetic"); font.setAttribute("size", 14);
    objects.appendChild(font);
    auto glyph = [&](QChar ch, int w, int h, int advance, int bx, int by, int offset) {
        auto init = doc.createElement("init"); init.setAttribute("literal", QString(ch)); init.setAttribute("code", ch.unicode());
        init.appendChild(doc.createTextNode(testInit("font", {
            {"enb",1}, {"code",ch.unicode()}, {"w",quint32(w)}, {"h",quint32(h)}, {"advance",quint32(advance)},
            {"bearing_x",quint32(bx)}, {"bearing_y",quint32(by)}, {"offset",quint32(offset)}, {"mask_size",quint32(w*h)}
        })));
        font.appendChild(init);
    };
    glyph('A',3,2,5,-1,-3,0); glyph('V',2,3,4,1,-2,6); glyph(' ',1,1,3,0,0,12); glyph(QChar(0x042F),2,2,4,0,-3,13);
    auto data = doc.createElement("data"); data.appendChild(doc.createTextNode("7,0,7,3,7,0,7,6,5,0,2,7,0,7,7,1,7")); font.appendChild(data);
    for (const auto &pair : {QStringLiteral("AV"), QStringLiteral("VA")}) {
        auto kern = doc.createElement("kerning"); kern.setAttribute("left", QString(pair[0])); kern.setAttribute("right", QString(pair[1]));
        kern.setAttribute("delta", pair == "AV" ? -2 : -1); font.appendChild(kern);
    }
    auto object = doc.createElement("text"); objects.appendChild(object);
    auto init = doc.createElement("init"); init.appendChild(doc.createTextNode(testInit("text", {
        {"enb",1}, {"color",0x563412}, {"x",quint32(x)}, {"y",quint32(y)}, {"char_count",quint32(text.size())}
    }))); object.appendChild(init);
    QStringList codes;
    for (const auto ch : text) codes.append(QString::number(ch.unicode()));
    data = doc.createElement("data"); data.appendChild(doc.createTextNode(codes.join(','))); object.appendChild(data);
    return doc;
}

FpgaPacketBundle compileTextFixture(const QDomDocument &doc, QString *error)
{
    const auto source = FpgaCompiledDocument::fromDomDocument(doc, error);
    if (!source.isValid()) return {};
    const auto scene = FpgaSceneCompiler().compile(source, error);
    if (!scene.isValid()) return {};
    return FpgaPacketCompiler().compile(scene, error);
}
}

// ProtocolTests - проверки протокола, моделей, интерфейса, текста и UART-сеанса.
class ProtocolTests : public QObject
{
    Q_OBJECT
    QTemporaryDir m_settings;
private slots:
    void initTestCase() {
        // Проверки окон не читают и не перезаписывают пользовательские настройки.
        qputenv("AVIONIX_SETTINGS_FILE",m_settings.filePath("designer.ini").toUtf8());
        auto location=ApplicationSettings::create();
        QVERIFY2(location.fileName().startsWith(m_settings.path()),qPrintable(location.fileName()));
        QVERIFY(installRussianTranslation(*qApp));
        ProjectManager::instance()->registerStandardTypes();
        AppearanceManager::instance()->applyAvionixTheme();
    }
    void themeControlsWidgetsAndPainting() {
        auto *appearance = AppearanceManager::instance();
        const auto restore = qScopeGuard([appearance] { appearance->applyAvionixTheme(); });
        QFile source(":/themes/themes/AvionixDesignerTheme.qss");
        QVERIFY(source.open(QIODevice::ReadOnly));
        QByteArray theme = source.readAll();
        theme.replace("@define accent = #00c8f0;", "@define accent = #a261d9;");
        theme.replace("@define canvas = #0a0f14;", "@define canvas = #292143;");
        theme.replace("@define pen.selection = 1 dash;", "@define pen.selection = 3 dot;");
        theme.replace("@define simulator.title.size = 20;", "@define simulator.title.size = 25;");
        QTemporaryFile changedTheme;
        QVERIFY(changedTheme.open());
        QCOMPARE(changedTheme.write(theme), theme.size());
        changedTheme.flush();

        FpgaScreenWidget screen;
        screen.resize(400, 240);
        QToolButton button;
        button.setObjectName("SettingsToolButton");
        button.setCheckable(true);
        button.setChecked(true);
        QVERIFY(appearance->loadStyleSheet(changedTheme.fileName()));
        button.ensurePolished();
        QVERIFY(!qApp->styleSheet().contains("${"));
        QCOMPARE(appearance->color("workspace.snapGrid"), QColor(162, 97, 217, 210));
        QCOMPARE(button.palette().color(QPalette::Highlight), appearance->color("accent"));
        QCOMPARE(button.iconSize(), QSize(32, 32));
        QCOMPARE(appearance->pen("pen.selection", Qt::white).style(), Qt::DotLine);
        QCOMPARE(appearance->pen("pen.selection", Qt::white).widthF(), 3.0);
        QCOMPARE(appearance->font("simulator.title", QFont()).pixelSize(), 25);
        QCOMPARE(screen.grab().toImage().pixelColor(0, 0), QColor("#292143"));
        auto swatch = appearance->colorSwatch("swatch.project", Qt::yellow).pixmap(34, 22);
        QCOMPARE(swatch.toImage().pixelColor(17, 11), QColor(Qt::yellow));
    }
    void invalidThemePreservesCurrentAppearance() {
        auto *appearance = AppearanceManager::instance();
        const auto previousStyle = qApp->styleSheet();
        const auto previousAccent = appearance->color("accent");
        for (const auto &text : {
                 "/* @define first = ${second}; @define second = ${first}; */ QWidget { color: ${first}; }",
                 "/* @define first = #ffffff; @define first = #000000; */",
                 "QWidget { color: ${missing}; }",
                 "/* @define invalid = alpha(#ffffff, 256); */ QWidget { color: ${invalid}; }"}) {
            QTemporaryFile invalid;
            QVERIFY(invalid.open());
            invalid.write(text);
            invalid.flush();
            QVERIFY(!appearance->loadStyleSheet(invalid.fileName()));
            QCOMPARE(qApp->styleSheet(), previousStyle);
            QCOMPARE(appearance->color("accent"), previousAccent);
        }
    }
    void themeToolbarAlignmentAndFieldFrames() {
        ViewportSettingsPanel toolbar;
        toolbar.resize(650, 100); toolbar.show(); QTest::qWait(5);
        auto *color = toolbar.findChild<QToolButton *>("SettingsColorButton");
        QVERIFY(color);
        for (auto *button : toolbar.findChildren<QToolButton *>("SettingsToolButton")) {
            QCOMPARE(color->geometry().top(), button->geometry().top());
            QCOMPARE(color->size(), button->size());
        }

        QComboBox combo; combo.addItems({"First", "Second"}); combo.resize(200, 42);
        QSpinBox spin; spin.setRange(0, 100); spin.setValue(42); spin.resize(140, 42);
        QDoubleSpinBox decimal; decimal.setValue(3.25); decimal.resize(140, 42);
        QComboBox compact; compact.setObjectName("WorkspaceLayerCombo"); compact.addItem("Layer 1");
        auto *appearance = AppearanceManager::instance();
        for (QWidget *field : QList<QWidget *>{&combo, &spin, &decimal, &compact}) {
            field->show(); field->clearFocus(); QTest::qWait(5);
            const QImage image = field->grab().toImage();
            // Native arrow backgrounds used to erase the right-hand border.
            const QColor border = appearance->color(field->hasFocus() ? "accent" : "border");
            QCOMPARE(image.pixelColor(0, image.height() / 2), border);
            QCOMPARE(image.pixelColor(image.width() - 1, image.height() / 2), border);
            // Transparent arrow backgrounds must still leave a visible glyph.
            const QRect glyphArea(image.width() - qRound(20 * image.devicePixelRatio()), 0,
                                  qRound(16 * image.devicePixelRatio()), image.height());
            int glyphPixels = 0;
            for (int y = glyphArea.top(); y <= glyphArea.bottom(); ++y)
                for (int x = glyphArea.left(); x <= glyphArea.right(); ++x) {
                    const QColor pixel = image.pixelColor(x, y), text = appearance->color("text");
                    if (qAbs(pixel.red() - text.red()) < 30 && qAbs(pixel.green() - text.green()) < 30
                        && qAbs(pixel.blue() - text.blue()) < 30) ++glyphPixels;
                }
            QVERIFY(glyphPixels > 3);
        }
        QStyleOptionSpinBox option;
        option.initFrom(&spin); option.rect = spin.rect(); option.buttonSymbols = spin.buttonSymbols();
        option.stepEnabled = QAbstractSpinBox::StepUpEnabled | QAbstractSpinBox::StepDownEnabled;
        const auto up = spin.style()->subControlRect(QStyle::CC_SpinBox, &option, QStyle::SC_SpinBoxUp, &spin);
        const auto down = spin.style()->subControlRect(QStyle::CC_SpinBox, &option, QStyle::SC_SpinBoxDown, &spin);
        QTest::mouseClick(&spin, Qt::LeftButton, Qt::NoModifier, up.center()); QCOMPARE(spin.value(), 43);
        QTest::mouseClick(&spin, Qt::LeftButton, Qt::NoModifier, down.center()); QCOMPARE(spin.value(), 42);
        QTest::mouseClick(&combo, Qt::LeftButton, Qt::NoModifier, QPoint(combo.width() - 12, combo.height() / 2));
        QVERIFY(combo.view()->isVisible()); combo.hidePopup();
    }
    void polymorphicClonesPreserveState() {
        auto *p = ProjectManager::instance();
        for (const auto &type : {"rectangle", "rectangle_a", "dashline", "RibonScale", "speed_scale", "pitch_scale", "bank_scale", "compass_scale", "rotationobject",
                                  "staticgroup", "aviahorizont", "layer3d", "text"}) {
            p->createNewProject("Clone",640,480,Qt::black);
            QVERIFY(p->addObject(type) >= 0);
            const auto source = p->getObjectAt(0);
            source->setCustomName("Independent copy"); source->setSelectionLocked(true);
            source->setViewVisible(false); source->setExportEnabled(false);
            source->setEditorRotationPivot(QPointF(.25,.75)); source->setEditRestrictionHint("Restriction");
            const auto copy = source->clone();
            QVERIFY(copy); QVERIFY(copy != source); QCOMPARE(copy->getTypeName(),source->getTypeName());
            QCOMPARE(copy->getProperties(),source->getProperties()); QCOMPARE(copy->serializeParams(),source->serializeParams());
            QCOMPARE(copy->getBoundingRect(),source->getBoundingRect()); QCOMPARE(copy->customName(),source->customName());
            QCOMPARE(copy->editorRotationPivot(),source->editorRotationPivot()); QCOMPARE(copy->editRestrictionHint(),source->editRestrictionHint());
            QVERIFY(copy->isSelectionLocked()); QVERIFY(!copy->isViewVisible()); QVERIFY(!copy->isExportEnabled());
            const auto bounds = source->getBoundingRect(); copy->moveBy(5,7); QCOMPARE(source->getBoundingRect(),bounds);
            copy->setCustomName("Changed copy"); QCOMPARE(source->customName(),QString("Independent copy"));
        }
        const auto source = QSharedPointer<RectangleObject>::create(); source->width=40; source->height=20;
        const auto axis = QSharedPointer<SymmetryAxis>::create(); axis->id=1; axis->position=100;
        const auto copy = QSharedPointer<SymmetryCopyObject>::create(source,axis);
        const auto scene = ObjectCloner::cloneScene({source,copy});
        const auto clonedCopy = qSharedPointerDynamicCast<SymmetryCopyObject>(scene[1]); QVERIFY(clonedCopy);
        QCOMPARE(clonedCopy->source(),scene[0]); QVERIFY(clonedCopy->source()!=source); QVERIFY(clonedCopy->axis()!=axis);
        axis->position=200; QCOMPARE(clonedCopy->axis()->position,100.);
    }
    void equalSpacingGeometry_data() {
        QTest::addColumn<QRectF>("moving");
        QTest::addColumn<QList<QRectF>>("targets");
        QTest::addColumn<int>("axis");
        QTest::addColumn<double>("tolerance");
        QTest::addColumn<bool>("matched");
        QTest::addColumn<double>("correction");
        const QList<QRectF> row = {{20,100,40,40}, {100,100,60,40}};
        QTest::newRow("continue-right") << QRectF(204,105,30,30) << row << int(Qt::Horizontal) << 8. << true << -4.;
        QTest::newRow("continue-left") << QRectF(-54,105,30,30) << row << int(Qt::Horizontal) << 8. << true << 4.;
        QTest::newRow("insert-different-widths") << QRectF(106,105,20,30)
            << QList<QRectF>{{20,100,40,40},{180,100,80,40}} << int(Qt::Horizontal) << 8. << true << 4.;
        QTest::newRow("vertical") << QRectF(105,204,30,30)
            << QList<QRectF>{{100,20,40,40},{100,100,40,60}} << int(Qt::Vertical) << 8. << true << -4.;
        QTest::newRow("touching") << QRectF(122,105,30,30)
            << QList<QRectF>{{20,100,40,40},{60,100,60,40}} << int(Qt::Horizontal) << 8. << true << -2.;
        QTest::newRow("fractional-gap") << QRectF(104,105,21,30)
            << QList<QRectF>{{20,100,40,40},{173,100,80,40}} << int(Qt::Horizontal) << 8. << true << 2.;
        QTest::newRow("outside-tolerance") << QRectF(210,105,30,30) << row << int(Qt::Horizontal) << 8. << false << 0.;
        QTest::newRow("other-row") << QRectF(204,160,30,30) << row << int(Qt::Horizontal) << 8. << false << 0.;
        QTest::newRow("no-common-row") << QRectF(204,100,30,100)
            << QList<QRectF>{{20,100,40,20},{100,160,60,20}} << int(Qt::Horizontal) << 8. << false << 0.;
        QTest::newRow("blocked-continuation") << QRectF(204,105,30,30)
            << QList<QRectF>{{20,100,40,40},{100,100,60,40},{180,100,15,40}} << int(Qt::Horizontal) << 8. << false << 0.;
        QTest::newRow("overlap-reference") << QRectF(204,105,30,30)
            << QList<QRectF>{{20,100,100,40},{100,100,60,40}} << int(Qt::Horizontal) << 8. << false << 0.;
        QTest::newRow("too-small-for-insertion") << QRectF(60,105,50,30) << row << int(Qt::Horizontal) << 8. << false << 0.;
        QTest::newRow("one-reference") << QRectF(204,105,30,30)
            << QList<QRectF>{{20,100,40,40}} << int(Qt::Horizontal) << 8. << false << 0.;
        QTest::newRow("zoomed-tolerance") << QRectF(200.5,105,30,30) << row << int(Qt::Horizontal) << .4 << false << 0.;
        QTest::newRow("invalid-bounds") << QRectF(204,105,0,30) << row << int(Qt::Horizontal) << 8. << false << 0.;
    }
    void equalSpacingGeometry() {
        QFETCH(QRectF, moving); QFETCH(QList<QRectF>, targets); QFETCH(int, axis);
        QFETCH(double, tolerance); QFETCH(bool, matched); QFETCH(double, correction);
        const auto match = EqualSpacing::find(moving, targets, Qt::Orientation(axis), tolerance);
        QCOMPARE(match.has_value(), matched);
        if (!match) return;
        QCOMPARE(match->correction, correction);
        QCOMPARE(match->guides.size(), 2);
        QVERIFY(match->guides.first().distance() >= 0.);
        QVERIFY(qAbs(match->guides.first().distance() - match->guides.last().distance()) < 1e-6);
        auto reversed = targets; std::reverse(reversed.begin(), reversed.end());
        QCOMPARE(EqualSpacing::find(moving, reversed, Qt::Orientation(axis), tolerance)->correction, correction);
    }
    void snapCompetitionAndConstraints() {
        ObjectSnapper::Options options; options.canvas = QSizeF(640,480); options.objectsEnabled = true;
        const QRectF original(240,105,30,30);
        const QList<QRectF> targets = {{20,100,40,40},{100,100,60,40}};
        auto result = ObjectSnapper::snapMove(original, {-36,0}, targets, options);
        QCOMPARE(original.translated(result.delta).left(), 200.); QCOMPARE(result.spacingGuides.size(), 2);
        options.gridEnabled = true; options.gridStep = 17;
        result = ObjectSnapper::snapMove(original, {-36,0}, targets, options);
        QCOMPARE(original.translated(result.delta).left(), 200.);
        for (const auto &guide : result.guides) QVERIFY(guide.orientation != Qt::Vertical); // Нет устаревшей линии сетки.
        ObjectSnapper::validateGuides(result, QRectF(190,105,30,30), targets, options);
        QVERIFY(result.spacingGuides.isEmpty()); // Ограничения не разрешили дойти до привязки.
        options.gridEnabled = false;
        const QRectF edgeCase(204,138,30,30);
        result = ObjectSnapper::snapMove(edgeCase, {}, targets, options);
        QCOMPARE(edgeCase.translated(result.delta).left(), 204.);
        QCOMPARE(edgeCase.translated(result.delta).top(), 140.);
        QVERIFY(result.spacingGuides.isEmpty()); // Вторая ось вывела объект из строки.
        options.verticalEnabled = false;
        result = ObjectSnapper::snapMove(original, {-36,7}, targets, options);
        QCOMPARE(result.delta.y(), 0.); QCOMPARE(original.translated(result.delta).left(), 200.);
        options.objectsEnabled = false;
        result = ObjectSnapper::snapMove(original, {-36,7}, targets, options);
        QCOMPARE(result.delta, QPointF(-36,0)); QVERIFY(result.guides.isEmpty()); QVERIFY(result.spacingGuides.isEmpty());
        options.objectsEnabled = true; options.verticalEnabled = true;
        auto closerEdge = targets; closerEdge.append(QRectF(205,300,30,30));
        result = ObjectSnapper::snapMove(original, {-36,0}, closerEdge, options);
        QCOMPARE(original.translated(result.delta).left(), 205.); QVERIFY(result.spacingGuides.isEmpty());
    }
    void automaticSpacingDrag_data() {
        QTest::addColumn<bool>("vertical"); QTest::addColumn<double>("zoom"); QTest::addColumn<bool>("grouped");
        QTest::newRow("horizontal") << false << 1. << false;
        QTest::newRow("vertical") << true << 1. << false;
        QTest::newRow("zoom-out") << false << .5 << false;
        QTest::newRow("zoom-in") << false << 2.5 << false;
        QTest::newRow("group-horizontal") << false << 1. << true;
        QTest::newRow("group-vertical") << true << 1. << true;
    }
    void automaticSpacingDrag() {
        QFETCH(bool, vertical); QFETCH(double, zoom); QFETCH(bool, grouped);
        auto *p = ProjectManager::instance(); p->createNewProject("Smart spacing",640,480,Qt::black);
        for (int i = 0; i < (grouped ? 4 : 3); ++i) p->addObject("rectangle");
        auto bounds = [vertical](const QRectF &r) { return vertical ? QRectF(r.y(),r.x(),r.height(),r.width()) : r; };
        QList<QRectF> rectangles = {{20,100,40,40},{100,100,60,40},{240,100,40,40}};
        if (grouped) { rectangles[2].setWidth(20); rectangles.append({260,100,20,40}); }
        for (int i = 0; i < rectangles.size(); ++i) {
            auto *r = dynamic_cast<RectangleObject *>(p->getObjectAt(i).data()); const auto b = bounds(rectangles[i]);
            r->x = b.x(); r->y = b.y(); r->width = b.width(); r->height = b.height();
            r->strokeColor = Qt::transparent; r->fillColor = QColor("#445566");
        }
        if (grouped) QVERIFY(p->groupObjects({2,3}) >= 0);
        p->setSnapToCanvas(false); p->setSnapToGrid(false); p->setSnapToObjects(true);
        auto state = p->editorViewState(); state.scale = zoom; p->setEditorViewState(state);
        ViewportPanel viewport; viewport.resize(640,480); viewport.show();
        viewport.setSelectedIndexes(grouped ? QList<int>{2,3} : QList<int>{2}); QTest::qWait(5);
        const double scale = .95 * zoom;
        auto point = [&](double x,double y) {
            if (vertical) std::swap(x,y);
            return QPoint(qRound((640 - 640*scale)/2 + x*scale),qRound((480 - 480*scale)/2 + y*scale));
        };
        auto move = [&](const QPoint &pos) {
            QMouseEvent event(QEvent::MouseMove,QPointF(pos),QPointF(viewport.mapToGlobal(pos)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(&viewport,&event);
        };
        const auto from = point(260,120), to = point(223,120);
        QTest::mousePress(&viewport,Qt::LeftButton,Qt::NoModifier,from);
        move(point(228,120)); move(to);
        auto actual = p->getObjectAt(2)->getBoundingRect();
        QCOMPARE(vertical ? actual.top() : actual.left(), 200.);
        QCOMPARE(vertical ? actual.left() : actual.top(), 100.);
        if (grouped) QCOMPARE(p->getObjectAt(3)->getBoundingRect().topLeft() - actual.topLeft(),
                              vertical ? QPointF(0,20) : QPointF(20,0));
        QImage withGuides;
        if (!vertical && zoom == 1. && !grouped) {
            const auto xml = p->buildCompiledFpgaXml().toByteArray();
            withGuides = viewport.grab().toImage();
            QVERIFY(withGuides.save(QCoreApplication::applicationDirPath()+"/smart-spacing.png"));
            QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), xml);
        }
        QTest::mouseRelease(&viewport,Qt::LeftButton,Qt::NoModifier,to);
        if (!withGuides.isNull()) {
            const auto withoutGuides = viewport.grab().toImage();
            int changed = 0;
            for (int y = point(0,116).y(); y <= point(0,124).y(); ++y)
                for (int x = point(65,0).x(); x <= point(95,0).x(); ++x) {
                    if (withGuides.pixel(x,y) != withoutGuides.pixel(x,y)) ++changed;
                }
            QVERIFY(changed > 20); // Размерные стрелки исчезают после отпускания мыши.
        }
        QVERIFY(p->undo()); QCOMPARE(p->getObjectAt(2)->getBoundingRect(), bounds(rectangles[2]));
        QVERIFY(p->redo()); actual = p->getObjectAt(2)->getBoundingRect();
        QCOMPARE(vertical ? actual.top() : actual.left(), 200.);
        QCOMPARE(p->getObjectAt(0)->getBoundingRect(), bounds(rectangles[0]));
        QCOMPARE(p->getObjectAt(1)->getBoundingRect(), bounds(rectangles[1]));
    }
    void spacingModifiersAndVisibility() {
        auto *p = ProjectManager::instance(); p->createNewProject("Spacing modifiers",640,480,Qt::black);
        for (int i = 0; i < 3; ++i) p->addObject("rectangle");
        for (int i = 0; i < 3; ++i) {
            auto *r = dynamic_cast<RectangleObject *>(p->getObjectAt(i).data());
            r->x = i == 0 ? 20 : i == 1 ? 100 : 240; r->y = 100;
            r->width = i == 1 ? 60 : 40; r->height = 40; r->strokeColor = Qt::transparent;
        }
        p->setSnapToCanvas(false); p->setSnapToGrid(false); p->setSnapToObjects(true);
        ViewportPanel viewport; viewport.resize(640,480); viewport.show(); viewport.setSelectedIndex(2); QTest::qWait(5);
        auto point = [](double x,double y) { return QPoint(qRound(16+x*.95),qRound(12+y*.95)); };
        auto move = [&](QPoint pos, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            QMouseEvent event(QEvent::MouseMove,QPointF(pos),QPointF(viewport.mapToGlobal(pos)),Qt::NoButton,Qt::LeftButton,modifiers);
            QApplication::sendEvent(&viewport,&event);
        };
        auto *moving = dynamic_cast<RectangleObject *>(p->getObjectAt(2).data());
        QTest::mousePress(&viewport,Qt::LeftButton,Qt::NoModifier,point(260,120));
        move(point(223,120)); QCOMPARE(moving->x,200.);
        QTest::keyPress(&viewport,Qt::Key_Alt); QVERIFY(moving->x > 202.);
        QVERIFY(p->snapToObjects()); QTest::keyRelease(&viewport,Qt::Key_Alt); QCOMPARE(moving->x,200.);
        move(point(223,135),Qt::ShiftModifier); QCOMPARE(moving->x,200.); QCOMPARE(moving->y,100.);
        QTest::keyRelease(&viewport,Qt::Key_Shift); QVERIFY(moving->y > 110.);
        move(point(223,120)); QTest::mouseRelease(&viewport,Qt::LeftButton,Qt::NoModifier,point(223,120));
        QVERIFY(p->setObjectViewVisible(0,false));
        QTest::mousePress(&viewport,Qt::LeftButton,Qt::NoModifier,point(220,120));
        move(point(224,120)); QVERIFY(moving->x > 202.); // Скрытый объект не задаёт интервал.
        QTest::mouseRelease(&viewport,Qt::LeftButton,Qt::NoModifier,point(224,120));
        QVERIFY(p->setObjectViewVisible(0,true)); p->setSnapToObjects(false);
        const double before = moving->x;
        QTest::mousePress(&viewport,Qt::LeftButton,Qt::NoModifier,point(before+20,120));
        move(point(223,120)); QVERIFY(qAbs(moving->x-200.) > 1.);
        QTest::mouseRelease(&viewport,Qt::LeftButton,Qt::NoModifier,point(223,120));
    }
    void rotationPivotMetadataAndExport() {
        auto *p=ProjectManager::instance(); QTemporaryDir temp;
        QImage raster(80,60,QImage::Format_ARGB32); raster.fill(Qt::transparent);
        { QPainter painter(&raster); painter.fillRect(QRect(30,25,20,10),Qt::white); }
        const auto png=temp.filePath("pivot.png"); QVERIFY(raster.save(png));
        for(bool imageType:{false,true}) {
            p->createNewProject("Pivot",320,240,Qt::black);
            if(imageType) QVERIFY(p->importImage(png,true)>=0); else QVERIFY(p->addObject("rotationobject")>=0);
            auto object=p->getObjectAt(0);
            if(auto *image=dynamic_cast<ImageObject *>(object.data())) { image->x=80; image->y=70; }
            if(auto *rotation=dynamic_cast<RotationObject *>(object.data())) {
                rotation->xRot=120;rotation->yRot=100;rotation->left=-40;rotation->right=40;rotation->top=-30;rotation->bottom=30;
                rotation->sinVal=0;rotation->cosVal=65536;rotation->maskImage=raster;rotation->restoreHardwareLayers({});
            }
            auto render=[](BaseObject *object) { QImage frame(320,240,QImage::Format_ARGB32); frame.fill(Qt::transparent); QPainter painter(&frame);object->draw(painter);painter.end();return frame; };
            QString error;
            const auto xmlBefore=p->buildCompiledFpgaXml().toByteArray();
            const auto bytesBefore=FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)); QVERIFY2(error.isEmpty(),qPrintable(error));
            const auto previewBefore=render(object.data());
            const QPointF pivot(112,98);
            QVERIFY(p->setObjectRotationPivot(0,pivot)); QCOMPARE(object->rotationCenter(),pivot);
            QCOMPARE(render(object.data()),previewBefore);
            QCOMPARE(p->buildCompiledFpgaXml().toByteArray(),xmlBefore);
            QCOMPARE(FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)),bytesBefore);
            QVERIFY(!p->setObjectRotationPivot(0,pivot));
            QVERIFY(!p->setObjectRotationPivot(0,QPointF(1000,1000)));
            QVERIFY(p->undo()); QVERIFY(!p->getObjectAt(0)->editorRotationPivot()); QCOMPARE(p->buildCompiledFpgaXml().toByteArray(),xmlBefore);
            QVERIFY(p->redo()); QCOMPARE(p->getObjectAt(0)->rotationCenter(),pivot);
            const auto path=temp.filePath("pivot.xml"); QVERIFY2(p->saveToFile(path),qPrintable(p->lastErrorMessage()));
            QFile f(path); QVERIFY(f.open(QIODevice::ReadOnly));QDomDocument doc;QVERIFY(doc.setContent(f.readAll()));f.close();
            const auto meta=doc.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object").firstChildElement("rotation-pivot");
            QVERIFY(!meta.isNull()); QCOMPARE(meta.attribute("canvas-x").toDouble(),pivot.x()); QCOMPARE(meta.attribute("canvas-y").toDouble(),pivot.y());
            QVERIFY(doc.documentElement().firstChildElement("objects").elementsByTagName("rotation-pivot").isEmpty());
            QVERIFY2(p->loadFromFile(path),qPrintable(p->lastErrorMessage()));
            object=p->getObjectAt(0); QVERIFY(QLineF(object->rotationCenter(),pivot).length()<1e-8);
            if(imageType) QVERIFY(dynamic_cast<ImageObject *>(object.data())->width<80); // Аппаратная маска обрезана; метка осталась на месте.
            const auto current=object;
            auto invalid=doc.cloneNode(true).toDocument();
            invalid.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object").firstChildElement("rotation-pivot").setAttribute("canvas-x","nan");
            QFile bad(temp.filePath("invalid-pivot.xml")); QVERIFY(bad.open(QIODevice::WriteOnly)); bad.write(invalid.toByteArray());bad.close();
            QVERIFY(!p->loadFromFile(bad.fileName())); QCOMPARE(p->getObjectAt(0),current);
            QVERIFY(p->copyObjects({0})); QCOMPARE(p->pasteObjects(QPointF(220,170)),QList<int>{0});
            const auto clone=p->getObjectAt(0);
            QCOMPARE(clone->editorRotationPivot(),object->editorRotationPivot());
            QVERIFY(QLineF(clone->rotationCenter()-clone->getBoundingRect().topLeft(),object->rotationCenter()-object->getBoundingRect().topLeft()).length()<1e-8);
            const auto clonePivot=clone->rotationCenter();
            QCOMPARE(p->createSymmetry({0},Qt::Vertical),QList<int>{1}); QVERIFY(p->detachSymmetryCopy(1));
            QVERIFY(QLineF(p->getObjectAt(1)->rotationCenter(),QPointF(320-clonePivot.x(),clonePivot.y())).length()<1e-6);
            object->setRotation(90); QVERIFY(QLineF(object->rotationCenter(),pivot).length()<.001);
            object->moveBy(7,9); QVERIFY(QLineF(object->rotationCenter(),pivot+QPointF(7,9)).length()<.001);
            // Старый XML без редакторского центра остаётся совместимым.
            auto legacy=doc.cloneNode(true).toDocument();auto first=legacy.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object");first.removeChild(first.firstChildElement("rotation-pivot"));
            QFile old(temp.filePath("legacy-pivot.xml"));QVERIFY(old.open(QIODevice::WriteOnly));old.write(legacy.toByteArray());old.close();
            QVERIFY2(p->loadFromFile(old.fileName()),qPrintable(p->lastErrorMessage()));QVERIFY(!p->getObjectAt(0)->editorRotationPivot());
        }
        p->createNewProject("Unsupported pivot",320,240,Qt::black);p->addObject("rectangle");
        QVERIFY(!p->setObjectRotationPivot(0,p->getObjectAt(0)->getBoundingRect().center()));
    }
    void rotationPivotCoordinateProperties() {
        auto *project = ProjectManager::instance(); QTemporaryDir temporary;
        for (const QString type : {QString("rotationobject"), QString("pitch_scale"), QString("bank_scale")}) {
            project->createNewProject("Exact pivot", 1920, 1080, Qt::black);
            QVERIFY(project->addObject(type) >= 0);
            auto object = project->getObjectAt(0);
            const auto center = object->rotationCenter();
            const auto bounds = object->getBoundingRect();
            const auto hardware = project->buildCompiledFpgaXml().toByteArray();
            ObjectPropertiesPanel properties; properties.resize(420, 820); properties.showSelectedObjects({0}); properties.show();
            auto *table = properties.findChild<QTableWidget *>("PropertiesTable"); QVERIFY(table);
            int rowX = -1, rowY = -1;
            for (int row = 0; row < table->rowCount(); ++row) {
                if (table->item(row, 0)->text() == "Ось вращения X") rowX = row;
                if (table->item(row, 0)->text() == "Ось вращения Y") rowY = row;
            }
            QVERIFY(rowX >= 0 && rowY >= 0);
            QVERIFY(table->item(rowX, 1)->flags().testFlag(Qt::ItemIsEditable));
            table->item(rowX, 1)->setText(QString::number(center.x()) + "+12.5");
            table->item(rowY, 1)->setText(QString::number(center.y()) + "-7.25");
            const auto expected = center + QPointF(12.5, -7.25);
            QVERIFY(QLineF(object->rotationCenter(), expected).length() < 1e-8);
            QCOMPARE(object->getBoundingRect(), bounds);
            QCOMPARE(project->buildCompiledFpgaXml().toByteArray(), hardware);
            QVERIFY(!project->setObjectProperty(object.data(), "Ось вращения X", "1/0"));
            QVERIFY(!project->setObjectProperty(object.data(), "Ось вращения Y", "nan"));
            QVERIFY(QLineF(object->rotationCenter(), expected).length() < 1e-8);
            QVERIFY(project->undo()); object = project->getObjectAt(0);
            QVERIFY(QLineF(object->rotationCenter(), QPointF(expected.x(), center.y())).length() < 1e-8);
            QVERIFY(project->redo()); object = project->getObjectAt(0);
            QVERIFY(QLineF(object->rotationCenter(), expected).length() < 1e-8);
            const auto path = temporary.filePath(type + ".xml");
            QVERIFY2(project->saveToFile(path), qPrintable(project->lastErrorMessage()));
            QVERIFY2(project->loadFromFile(path), qPrintable(project->lastErrorMessage()));
            QVERIFY(QLineF(project->getObjectAt(0)->rotationCenter(), expected).length() < .02);
            if (type == "rotationobject") {
                properties.showSelectedObjects({0}); QTest::qWait(5);
                QVERIFY(properties.grab().save(QCoreApplication::applicationDirPath() + "/rotation-pivot-properties.png"));
            }
        }
        project->createNewProject("Mixed pivots", 1920, 1080, Qt::black);
        project->addObject("bank_scale"); project->addObject("pitch_scale");
        QVERIFY(project->setObjectsProperty(project->getObjects(), "Ось вращения X", "1000.25"));
        for (const auto &object : project->getObjects()) QVERIFY(qAbs(object->rotationCenter().x() - 1000.25) < 1e-8);
        QVERIFY(project->undo());
        for (const auto &object : project->getObjects()) QCOMPARE(object->rotationCenter().x(), 960.0);
        project->addObject("rectangle"); ObjectPropertiesPanel properties; properties.showSelectedObjects({0});
        auto *table = properties.findChild<QTableWidget *>("PropertiesTable");
        for (int row = 0; row < table->rowCount(); ++row) QVERIFY(!BaseObject::isRotationPivotProperty(table->item(row, 0)->text()));
    }
    void overlappingCanvasObjectSelection() {
        auto *project = ProjectManager::instance(); project->createNewProject("Overlap", 640, 480, Qt::black);
        for (int i = 0; i < 3; ++i) {
            project->addObject("rectangle");
            auto *rectangle = static_cast<RectangleObject *>(project->getObjectAt(0).data());
            rectangle->x = 100; rectangle->y = 100; rectangle->width = 200; rectangle->height = 200;
            rectangle->setCustomName(QString("Объект %1").arg(3 - i));
        }
        ViewportPanel viewport; viewport.resize(640, 480); viewport.show(); QTest::qWait(5);
        const QPoint point(qRound(16 + 175 * .95), qRound(12 + 180 * .95));
        const auto before = project->buildCompiledFpgaXml().toByteArray();
        for (int expected : {0, 1, 2, 0}) {
            QTest::mouseClick(&viewport, Qt::LeftButton, Qt::NoModifier, point);
            QCOMPARE(viewport.getSelectedIndexes(), QList<int>{expected});
        }
        QCOMPARE(project->buildCompiledFpgaXml().toByteArray(), before);
        QTest::mousePress(&viewport, Qt::LeftButton, Qt::NoModifier, point);
        QTRY_VERIFY_WITH_TIMEOUT(viewport.findChild<QMenu *>("ViewportObjectPicker"), 1200);
        QPointer<QMenu> menu = viewport.findChild<QMenu *>("ViewportObjectPicker");
        QVERIFY(menu->isVisible()); QCOMPARE(menu->actions().size(), 4);
        const auto choice = menu->actionGeometry(menu->actions()[3]).center();
        QTest::mouseMove(menu, choice);
        QTest::mouseRelease(menu, Qt::LeftButton, Qt::NoModifier, choice);
        QTest::mouseRelease(&viewport, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(viewport.getSelectedIndexes(), QList<int>{2});
        QCOMPARE(project->buildCompiledFpgaXml().toByteArray(), before);
        QTest::qWait(5);
        QTest::mousePress(&viewport, Qt::LeftButton, Qt::NoModifier, point);
        QTRY_VERIFY_WITH_TIMEOUT(viewport.findChild<QMenu *>("ViewportObjectPicker"), 1200);
        menu = viewport.findChild<QMenu *>("ViewportObjectPicker");
        QVERIFY(viewport.grab().save(QCoreApplication::applicationDirPath() + "/overlapping-objects.png"));
        QVERIFY(menu->grab().save(QCoreApplication::applicationDirPath() + "/overlapping-object-picker.png"));
        QTest::keyClick(menu, Qt::Key_Escape);
        QTest::mouseRelease(&viewport, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(viewport.getSelectedIndexes(), QList<int>{2});
        project->getObjectAt(1)->setSelectionLocked(true); viewport.setSelectedIndexes({});
        for (int expected : {0, 2, 0}) {
            QTest::mouseClick(&viewport, Qt::LeftButton, Qt::NoModifier, point);
            QCOMPARE(viewport.getSelectedIndexes(), QList<int>{expected});
        }
        project->getObjectAt(1)->setSelectionLocked(false);
        const auto moving = project->getObjectAt(0); const auto bounds = moving->getBoundingRect();
        QTest::mousePress(&viewport, Qt::LeftButton, Qt::NoModifier, point);
        const QPoint end = point + QPoint(40, 0);
        QMouseEvent move(QEvent::MouseMove, end, viewport.mapToGlobal(end), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&viewport, &move);
        QTest::mouseRelease(&viewport, Qt::LeftButton, Qt::NoModifier, end);
        QCOMPARE(viewport.getSelectedIndexes(), QList<int>{0}); QVERIFY(moving->getBoundingRect() != bounds);
        QVERIFY(project->undo());
        project->getObjectAt(0)->setViewVisible(false); viewport.setSelectedIndexes({});
        QTest::mouseClick(&viewport, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(viewport.getSelectedIndexes(), QList<int>{1});
        project->getObjectAt(0)->setViewVisible(true);
        QVERIFY(project->groupObjects({0, 1}) >= 0); viewport.setSelectedIndexes({});
        QTest::mouseClick(&viewport, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(viewport.getSelectedIndexes(), (QList<int>{0, 1}));
        QTest::mouseClick(&viewport, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(viewport.getSelectedIndexes(), QList<int>{2});
    }
    void rotationPivotGestureAndRotation() {
        auto *p=ProjectManager::instance();p->createNewProject("Pivot gesture",640,480,Qt::black);p->addObject("rotationobject");
        auto *rotation=dynamic_cast<RotationObject *>(p->getObjectAt(0).data());
        rotation->xRot=220;rotation->yRot=180;rotation->left=-40;rotation->right=40;rotation->top=-30;rotation->bottom=30;
        rotation->maskImage=QImage(80,60,QImage::Format_ARGB32);rotation->maskImage.fill(Qt::white);rotation->restoreHardwareLayers({});rotation->setRotation(25);
        ViewportPanel viewport;viewport.resize(640,480);viewport.show();viewport.setSelectedIndex(0);QTest::qWait(5);
        auto state=p->editorViewState();state.scale=1.4;state.offset=QPointF(25,-15);p->setEditorViewState(state);
        const double scale=.95*state.scale;
        auto point=[&](const QPointF &p) { return QPoint(qRound(320-320*scale+state.offset.x()+p.x()*scale),qRound(240-240*scale+state.offset.y()+p.y()*scale)); };
        const auto desired=rotation->rotationFrame().map(QPointF(.25,.4));
        const auto xml=p->buildCompiledFpgaXml().toByteArray();
        QTest::mouseClick(&viewport,Qt::LeftButton,EditorGestures::rotationPivotModifiers,point(desired));
        QVERIFY(rotation->editorRotationPivot());QVERIFY(QLineF(rotation->rotationCenter(),desired).length()<1.);QCOMPARE(p->buildCompiledFpgaXml().toByteArray(),xml);
        QCOMPARE(viewport.getSelectedIndexes(),QList<int>{0});
        rotation->setRotation(0);const auto pivot=rotation->rotationCenter();
        const auto bounds=rotation->getBoundingRect();const auto handle=QPointF(bounds.center().x(),bounds.top()-24/scale);
        const auto from=point(handle);QTransform turn;turn.rotate(90);const auto to=point(pivot+turn.map(handle-pivot));
        QTest::mousePress(&viewport,Qt::LeftButton,Qt::NoModifier,from);
        // Нулевое перемещение ручки не должно давать скачок угла.
        QMouseEvent still(QEvent::MouseMove,QPointF(from),QPointF(viewport.mapToGlobal(from)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&viewport,&still);
        QVERIFY(qAbs(rotation->getAngleDegrees())<.001);
        QMouseEvent move(QEvent::MouseMove,QPointF(to),QPointF(viewport.mapToGlobal(to)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&viewport,&move);
        QTest::mouseRelease(&viewport,Qt::LeftButton,Qt::NoModifier,to);
        QVERIFY(qAbs(rotation->getAngleDegrees()-90)<1.);QVERIFY(QLineF(rotation->rotationCenter(),pivot).length()<.01);
        viewport.grab().save(QCoreApplication::applicationDirPath()+"/rotation-pivot.png");
        QVERIFY(p->undo());rotation=dynamic_cast<RotationObject *>(p->getObjectAt(0).data());QVERIFY(qAbs(rotation->getAngleDegrees())<.001);QVERIFY(QLineF(rotation->rotationCenter(),pivot).length()<.01);
        // У длинного повёрнутого объекта ручка тоже поворачивается и остаётся снаружи.
        rotation->setEditorRotationPivot(std::nullopt);rotation->xRot=320;rotation->yRot=240;
        rotation->left=-100;rotation->right=100;rotation->top=-10;rotation->bottom=10;rotation->setRotation(90);
        viewport.setSelectedIndex(0);
        const auto polygon=rotation->selectionPolygon();const auto edge=polygon[1]-polygon[0];
        const auto handlePosition=(polygon[0]+polygon[1])/2+QPointF(edge.y(),-edge.x())*(24/scale/QLineF(polygon[0],polygon[1]).length());
        const auto same=point(handlePosition);
        QTest::mouseClick(&viewport,Qt::LeftButton,EditorGestures::rotationPivotModifiers,same);
        QVERIFY(!rotation->editorRotationPivot());
        const auto stationaryPivot=rotation->rotationCenter();QTest::mousePress(&viewport,Qt::LeftButton,Qt::NoModifier,same);
        QTransform further;further.rotate(45);const auto far=point(stationaryPivot+further.map(handlePosition-stationaryPivot));
        QMouseEvent overlap(QEvent::MouseMove,QPointF(far),QPointF(viewport.mapToGlobal(far)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&viewport,&overlap);
        QTest::mouseRelease(&viewport,Qt::LeftButton,Qt::NoModifier,far);QVERIFY(qAbs(rotation->getAngleDegrees()-135)<1.);QCOMPARE(rotation->rotationCenter(),stationaryPivot);
        // Выбор точки на другом цветном слое и общий поворот нескольких слоёв.
        RotationObject multi;multi.left=-40;multi.right=40;multi.top=-30;multi.bottom=30;multi.xRot=120;multi.yRot=100;multi.cosVal=65536;
        multi.restoreHardwareLayers({{-40,-30,40,30,120,100,0,65536,Qt::red,true},{-40,-30,40,30,180,100,0,65536,Qt::green,true}});
        const QPointF secondLayerPoint(200,100);QVERIFY(multi.contains(secondLayerPoint));multi.setEditorRotationPivot(multi.rotationFrame().inverted().map(secondLayerPoint));
        multi.setRotation(90);QVERIFY(QLineF(multi.rotationCenter(),secondLayerPoint).length()<.001);
        QCOMPARE(multi.hardwareLayers()[0].xRot,200.);QCOMPARE(multi.hardwareLayers()[0].yRot,20.);
        QCOMPARE(multi.hardwareLayers()[1].xRot,200.);QCOMPARE(multi.hardwareLayers()[1].yRot,80.);
    }
    void symmetryLifecycleAndXml() {
        auto *p=ProjectManager::instance(); p->createNewProject("Symmetry",320,240,Qt::black);
        p->addObject("rectangle"); p->addObject("rectangle");
        for(int i=0;i<2;++i) { auto *r=dynamic_cast<RectangleObject *>(p->getObjectAt(i).data()); r->x=25+i*20; r->y=30+i*40; r->width=40; r->height=20; }
        QVERIFY(p->renameObject(0,"Левый прибор"));
        QString error; const auto before=FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)); QVERIFY2(error.isEmpty(),qPrintable(error));
        QVERIFY(p->groupObjects({0,1})>=0);
        QCOMPARE(p->createSymmetry({0,1},Qt::Vertical),(QList<int>{1,3}));
        QCOMPARE(p->getObjectCount(),4); QCOMPARE(p->symmetryAxes().size(),1);
        QCOMPARE(p->groupMembersForObject(0),(QList<int>{0,2}));
        auto *copy=dynamic_cast<SymmetryCopyObject *>(p->getObjectAt(1).data()); QVERIFY(copy);
        QCOMPARE(copy->customName(),QStringLiteral("3. Левый прибор — копия")); QCOMPARE(copy->source(),p->getObjectAt(0));
        QCOMPARE(copy->getBoundingRect().center().x(),320-p->getObjectAt(0)->getBoundingRect().center().x());
        QVERIFY(!copy->isExportEnabled()); QVERIFY(!copy->canMove()); QVERIFY(!copy->canResize());
        QVERIFY(!p->setObjectExportEnabled(1,true)); copy->setExportEnabled(true); QVERIFY(!copy->isExportEnabled());
        QVERIFY(!p->copyObjects({1})); QVERIFY(!p->canCreateSymmetry({1}));
        QCOMPARE(FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)),before);
        QSignalSpy changed(copy,&BaseObject::changed);
        QVERIFY(p->setObjectProperty(p->getObjectAt(0).data(),"X","35")); QVERIFY(!changed.isEmpty());
        const auto original=p->getObjectAt(0)->getBoundingRect();
        const int axisId=p->symmetryAxes().first()->id;
        QVERIFY(p->setSymmetryAxisPosition(axisId,170)); QCOMPARE(p->getObjectAt(0)->getBoundingRect(),original);
        QCOMPARE(copy->getBoundingRect().center().x(),340-original.center().x());
        QVERIFY(p->undo()); QCOMPARE(p->symmetryAxes().first()->position,160.);
        copy=dynamic_cast<SymmetryCopyObject *>(p->getObjectAt(1).data()); QCOMPARE(copy->source(),p->getObjectAt(0));
        auto *other=dynamic_cast<SymmetryCopyObject *>(p->getObjectAt(3).data()); QCOMPARE(copy->axis(),other->axis());
        QVERIFY(p->redo()); QCOMPARE(p->symmetryAxes().first()->position,170.);
        QVERIFY(p->reorderObjects({3,2,1,0}));
        QTemporaryDir temp; const auto path=temp.filePath("symmetry.xml"); QVERIFY2(p->saveToFile(path),qPrintable(p->lastErrorMessage()));
        QFile file(path); QVERIFY(file.open(QIODevice::ReadOnly)); QDomDocument xml; QVERIFY(xml.setContent(file.readAll())); file.close();
        auto editor=xml.documentElement().firstChildElement("editor"); QCOMPARE(editor.firstChildElement("symmetry").elementsByTagName("axis").size(),1);
        QCOMPARE(xml.documentElement().firstChildElement("objects").elementsByTagName("rectangle").size(),2);
        QVERIFY2(p->loadFromFile(path),qPrintable(p->lastErrorMessage()));
        copy=dynamic_cast<SymmetryCopyObject *>(p->getObjectAt(0).data()); QVERIFY(copy); QCOMPARE(copy->source(),p->getObjectAt(1));
        QVERIFY(p->setObjectProperty(copy->source().data(),"Y","110"));
        QCOMPARE(copy->getBoundingRect().top(),copy->source()->getBoundingRect().top());
        const auto copyBounds=copy->getBoundingRect(); QVERIFY(p->detachSymmetryCopy(0));
        QVERIFY(!p->isSymmetryCopy(0)); QVERIFY(p->getObjectAt(0)->isExportEnabled()); QCOMPARE(p->getObjectAt(0)->getBoundingRect(),copyBounds);
        QCOMPARE(p->symmetryAxes().size(),1); QVERIFY(p->undo()); QVERIFY(p->isSymmetryCopy(0));
        QVERIFY(p->redo()); QVERIFY(!p->isSymmetryCopy(0));
        QVERIFY(p->saveToFile(path)); QVERIFY(p->loadFromFile(path));
        QVERIFY(!p->isSymmetryCopy(0)); QVERIFY(p->isSymmetryCopy(2));
        // Повреждённые связи отклоняются атомарно, не меняя открытый проект.
        const int count=p->getObjectCount(); const auto current=p->getObjectAt(0);
        for(int failure=0;failure<4;++failure) {
            auto invalid=xml.cloneNode(true).toDocument(); auto e=invalid.documentElement().firstChildElement("editor");
            auto relation=e.elementsByTagName("symmetry-copy").at(0).toElement();
            if(failure==0) relation.setAttribute("source","missing");
            if(failure==1) relation.setAttribute("axis-id",999);
            if(failure==2) relation.parentNode().firstChildElement("flags").setAttribute("export-enabled","true");
            if(failure==3) e.firstChildElement("symmetry").firstChildElement("axis").setAttribute("position","nan");
            QFile bad(temp.filePath("invalid.xml")); QVERIFY(bad.open(QIODevice::WriteOnly)); bad.write(invalid.toByteArray()); bad.close();
            QVERIFY(!p->loadFromFile(bad.fileName())); QCOMPARE(p->getObjectCount(),count); QCOMPARE(p->getObjectAt(0),current);
        }
        QVERIFY(p->removeObjects({3})); QVERIFY(!p->isSymmetryCopy(0)); QCOMPARE(p->symmetryAxes().size(),0);
        QVERIFY(p->undo()); QCOMPARE(p->symmetryAxes().size(),1);
        p->createNewProject("Excluded",320,240,Qt::black);
        for(const auto &type:{"aviahorizont","layer3d","text"}) { QVERIFY(p->addObject(type)>=0); QVERIFY(!p->canCreateSymmetry({0})); QVERIFY(p->createSymmetry({0},Qt::Horizontal).isEmpty()); }
    }
    void symmetryReflectionAndDetach() {
        auto *p=ProjectManager::instance(); QTemporaryDir temp;
        QImage mask(3,2,QImage::Format_ARGB32); mask.fill(Qt::transparent);
        mask.setPixelColor(0,0,QColor(255,0,0,255)); mask.setPixelColor(2,0,QColor(0,255,0,109)); mask.setPixelColor(1,1,QColor(0,0,255,255));
        const auto png=temp.filePath("asymmetric.png"); QVERIFY(mask.save(png));
        QFile svg(temp.filePath("asymmetric.svg")); QVERIFY(svg.open(QIODevice::WriteOnly));
        svg.write("<svg xmlns='http://www.w3.org/2000/svg' width='30' height='20'><path fill='#ff0000' d='M0 0H30V5H5V20H0Z'/></svg>"); svg.close();
        auto render=[](BaseObject *object) { QImage image(256,192,QImage::Format_ARGB32); image.fill(Qt::transparent); QPainter painter(&image); painter.setRenderHint(QPainter::Antialiasing); object->draw(painter); painter.end(); return image; };
        auto difference=[](const QImage &first,const QImage &second) { const auto a=first.convertToFormat(QImage::Format_ARGB32_Premultiplied), b=second.convertToFormat(QImage::Format_ARGB32_Premultiplied); int difference=0; for(int y=0;y<a.height();++y) for(int x=0;x<a.width();++x) { const auto ca=a.pixel(x,y), cb=b.pixel(x,y); for(int d:{qAbs(qAlpha(ca)-qAlpha(cb)),qAbs(qRed(ca)-qRed(cb)),qAbs(qGreen(ca)-qGreen(cb)),qAbs(qBlue(ca)-qBlue(cb))}) difference=qMax(difference,d); } return difference; };
        for(const auto orientation:{Qt::Vertical,Qt::Horizontal}) for(const auto &type:QStringList{"rectangle","dashline","RibonScale","staticgroup","optimized","rotationobject","rotation-layers","image","rotating-image","svg"}) {
            p->createNewProject(type,256,192,Qt::black);
            if(type=="image" || type=="rotating-image" || type=="svg") QVERIFY(p->importImage(type=="svg"?svg.fileName():png,type=="rotating-image")>=0);
            else QVERIFY(p->addObject(type=="rotation-layers"?"rotationobject":(type=="optimized"?"staticgroup":type))>=0);
            auto source=p->getObjectAt(0); source->setExportEnabled(false);
            if(auto *v=dynamic_cast<RectangleObject *>(source.data())) { v->x=20;v->y=30;v->width=40;v->height=25;v->strokeWidth=3;v->strokeColor=Qt::green;v->fillColor=Qt::red; }
            if(auto *v=dynamic_cast<DashedLineObject *>(source.data())) { v->x0=20;v->y0=30;v->x1=65;v->y1=47;v->lineWidth=3;v->dashPeriod=16;v->dashLength=7;v->dashPhase=5; }
            if(auto *v=dynamic_cast<RibbonScaleObject *>(source.data())) { v->left=20;v->right=60;v->top=30;v->bottom=76;v->period=13;v->lineWidth=3;v->yStart=35; }
            if(auto *v=dynamic_cast<StaticGroupObject *>(source.data())) { v->states={{20,30,3,2,0,Qt::red,true},{30,50,3,2,6,Qt::green,false}}; v->maskImages={mask,mask}; }
            if(auto *v=dynamic_cast<RotationObject *>(source.data())) {
                v->left=-2;v->right=1;v->top=-1;v->bottom=1;v->xRot=40;v->yRot=60;v->sinVal=39441;v->cosVal=52339;v->maskImage=mask;v->color=Qt::red;
                if(type=="rotation-layers") v->restoreHardwareLayers({{-2,-1,1,1,40,60,39441,52339,Qt::red,true},{-2,-1,1,1,60,50,-39441,52339,Qt::green,true}});
            }
            if(auto *v=dynamic_cast<ImageObject *>(source.data())) { v->x=20;v->y=30; if(v->isRotationObject()) v->setRotation(29); }
            if(type=="optimized"){QString error;QVERIFY2(p->applyStaticImageDocument(0,StaticImageDocument::fromObject(*source),&error),qPrintable(error));source=p->getObjectAt(0);}
            const auto original=render(source.data());
            QCOMPARE(p->createSymmetry({0},orientation),(QList<int>{1}));
            const auto mirrored=render(p->getObjectAt(1).data());
            QVERIFY2(difference(mirrored,original.mirrored(orientation==Qt::Vertical,orientation==Qt::Horizontal))<=4,qPrintable("Preview "+type+" difference="+QString::number(difference(mirrored,original.mirrored(orientation==Qt::Vertical,orientation==Qt::Horizontal)))));
            const auto copyPath=temp.filePath("dependent.xml"); QVERIFY2(p->saveToFile(copyPath),qPrintable(p->lastErrorMessage()));
            QVERIFY2(p->loadFromFile(copyPath),qPrintable(p->lastErrorMessage()));
            QCOMPARE(render(p->getObjectAt(1).data()),mirrored);
            QVERIFY(p->detachSymmetryCopy(1)); QVERIFY(!p->isSymmetryCopy(1));
            const auto baked=render(p->getObjectAt(1).data());
            QVERIFY2(difference(mirrored,baked)<=4,qPrintable("Detach "+type+" / "+QString::number(orientation)+" difference="+QString::number(difference(mirrored,baked))));
            QVERIFY(p->getObjectAt(1)->isExportEnabled());
            if(dynamic_cast<ImageObject *>(p->getObjectAt(1).data())) {
                QVERIFY(p->setObjectExportEnabled(1,false));
                const auto disabledPath=temp.filePath("disabled-mirror.xml"); QVERIFY2(p->saveToFile(disabledPath),qPrintable(p->lastErrorMessage()));
                QVERIFY2(p->loadFromFile(disabledPath),qPrintable(p->lastErrorMessage()));
                QCOMPARE(render(p->getObjectAt(1).data()),baked); QVERIFY(p->setObjectExportEnabled(1,true));
            }
            const auto detachedPath=temp.filePath("detached.xml"); QVERIFY2(p->saveToFile(detachedPath),qPrintable(type+": "+p->lastErrorMessage()));
            QVERIFY2(p->loadFromFile(detachedPath),qPrintable(p->lastErrorMessage())); QVERIFY(!p->isSymmetryCopy(1));
        }
    }
    void symmetryInterfaceAndAxisDrag() {
        auto *p=ProjectManager::instance(); p->createNewProject("Symmetry interface",640,480,QColor("#121922")); p->addObject("rectangle");
        auto *r=dynamic_cast<RectangleObject *>(p->getObjectAt(0).data()); r->x=50;r->y=60;r->width=60;r->height=40;
        p->renameObject(0,QStringLiteral("Прибор")); p->setSnapToCanvas(false);p->setSnapToGrid(false);p->setSnapToObjects(false);p->setShowGrid(true);
        AppearanceManager::instance()->applyAvionixTheme();
        MainWindow window; window.resize(1400,1000); window.show(); window.activateWindow(); QTest::qWait(20);
        window.resize(1400,1000); QTest::qWait(10);
        auto *canvas=window.findChild<ViewportPanel *>(); auto *list=window.findChild<ObjectListPanel *>(); QVERIFY(canvas && list);
        auto *vertical=window.findChild<QToolButton *>("VerticalSymmetryButton"); auto *horizontal=window.findChild<QToolButton *>("HorizontalSymmetryButton"); QVERIFY(vertical && horizontal);
        QVERIFY(!vertical->isEnabled()); QVERIFY(!horizontal->isEnabled());
        auto point=[&](double x,double y) {
            const auto state=p->editorViewState(); const double scale=qMin(canvas->width()/640.,canvas->height()/480.)*.95*state.scale;
            return QPoint(qRound((canvas->width()-640*scale)/2+state.offset.x()+x*scale),qRound((canvas->height()-480*scale)/2+state.offset.y()+y*scale));
        };
        QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,point(80,80));
        QVERIFY(vertical->isEnabled()); QVERIFY(horizontal->isEnabled()); QCOMPARE(vertical->size(),window.findChild<QToolButton *>("MergeStaticButton")->size());
        vertical->click(); QCOMPARE(p->getObjectCount(),2); QCOMPARE(canvas->getSelectedIndexes(),QList<int>{0});
        auto state=p->editorViewState();state.scale=1.25;state.offset=QPointF(17,-13);p->setEditorViewState(state);
        auto drag=[&](QPoint from,const QList<QPoint> &positions) {
            QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,from);
            for(const auto &position:positions) { QMouseEvent move(QEvent::MouseMove,QPointF(position),QPointF(canvas->mapToGlobal(position)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier); QApplication::sendEvent(canvas,&move); }
            QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,positions.last());
        };
        const auto parentBounds=p->getObjectAt(0)->getBoundingRect();
        drag(point(320,160),{point(324,160),point(327,160),point(330,160)});
        QVERIFY(qAbs(p->symmetryAxes().first()->position-330)<1.); QCOMPARE(p->getObjectAt(0)->getBoundingRect(),parentBounds);
        QVERIFY(p->undo()); QCOMPARE(p->symmetryAxes().first()->position,320.); // Весь жест — одна отмена.
        canvas->setSelectedIndex(0); list->selectRows({0});
        const auto press=point(80,80), target=point(95,80);
        const double totalScale=qMin(canvas->width()/640.,canvas->height()/480.)*.95*p->editorViewState().scale;
        drag(press,{point(85,80),point(90,80),target});
        r=dynamic_cast<RectangleObject *>(p->getObjectAt(0).data()); QVERIFY(qAbs(r->x-(50+(target.x()-press.x())/totalScale))<.01);
        auto *copy=dynamic_cast<SymmetryCopyObject *>(p->getObjectAt(1).data()); QVERIFY(copy);
        QCOMPARE(copy->getBoundingRect().center().x()+r->getBoundingRect().center().x(),640.);
        // После сдвига оси ограничение применяется и к зеркальной стороне.
        const int axis=p->symmetryAxes().first()->id; QVERIFY(p->setSymmetryAxisPosition(axis,340));
        canvas->setSelectedIndex(0); QTest::keyClick(canvas,Qt::Key_Left,Qt::ShiftModifier);
        QVERIFY(copy->getBoundingRect().right()<=640.00001);
        const double x=r->x; canvas->setSelectedIndex(1); QTest::keyClick(canvas,Qt::Key_Left); QCOMPARE(r->x,x);
        ObjectPropertiesPanel properties; properties.showObjectProperties(1);
        auto *layer=properties.findChild<QComboBox *>("ObjectLayerCombo"); QVERIFY(layer && !layer->isEnabled());
        auto *rows=list->findChild<QListWidget *>(); QVERIFY(rows); QWidget *copyRow=nullptr; QToolButton *detach=nullptr;
        for(int i=0;i<rows->count();++i) {
            auto *row=rows->itemWidget(rows->item(i));
            for(auto *button:row->findChildren<QToolButton *>()) if(button->property("symmetryDetach").toBool()) { copyRow=row;detach=button; }
        }
        QVERIFY(copyRow && detach); QVERIFY(!detach->isCheckable()); QCOMPARE(detach->size(),QSize(30,30)); QCOMPARE(detach->iconSize(),QSize(24,24));
        auto *check=copyRow->findChild<QCheckBox *>("ObjectExportCheck"); QVERIFY(check && !check->isEnabled() && !check->isChecked());
        canvas->resetView(); list->selectRows({1}); list->selectionChanged({1}); QTest::qWait(1);
        window.grab().save(QCoreApplication::applicationDirPath()+"/symmetry-interface.png");
        window.findChild<EditorWorkspacePanel *>()->grab().save(QCoreApplication::applicationDirPath()+"/symmetry-workspace.png");
        detach->click(); QVERIFY(!p->isSymmetryCopy(1)); QVERIFY(p->getObjectAt(1)->isExportEnabled()); QVERIFY(p->symmetryAxes().isEmpty());
        QTest::qWait(1);
        for(auto *button:list->findChildren<QToolButton *>()) QVERIFY(!button->property("symmetryDetach").toBool());
        QVERIFY(p->undo()); QVERIFY(p->isSymmetryCopy(1)); QCOMPARE(p->symmetryAxes().size(),1);
        const auto bounds=p->getObjectAt(0)->getBoundingRect(); QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,point(bounds.center().x(),bounds.center().y()));
        QVERIFY(horizontal->isEnabled()); horizontal->click(); QCOMPARE(p->symmetryAxes().size(),2);
        QSharedPointer<SymmetryAxis> hAxis;
        for(const auto &axis:p->symmetryAxes()) if(axis->orientation==Qt::Horizontal) hAxis=axis;
        QVERIFY(hAxis); drag(point(200,240),{point(200,245),point(200,250)}); QVERIFY(qAbs(hAxis->position-250)<1.);
    }
    void symmetryLayersAndClipboard() {
        auto *p=ProjectManager::instance(); p->createNewProject("Symmetry layers",640,480,Qt::black); p->addObject("rectangle");
        QCOMPARE(p->createSymmetry({0},Qt::Vertical),(QList<int>{1}));
        const int group=p->groupObjects({0,1}); QVERIFY(group>=0);
        QVERIFY(p->setGroupExportEnabled(group,false)); QVERIFY(!p->getObjectAt(0)->isExportEnabled());
        QVERIFY(p->setGroupExportEnabled(group,true)); QVERIFY(p->getObjectAt(0)->isExportEnabled()); QVERIFY(!p->getObjectAt(1)->isExportEnabled());
        const int duplicated=p->duplicateEditorLayer(1); QVERIFY(duplicated>1); QCOMPARE(p->getObjectCount(),4); QCOMPARE(p->symmetryAxes().size(),2);
        auto *copy=dynamic_cast<SymmetryCopyObject *>(p->getObjectAt(1).data()); QVERIFY(copy); QCOMPARE(copy->source(),p->getObjectAt(0));
        auto *old=dynamic_cast<SymmetryCopyObject *>(p->getObjectAt(3).data()); QVERIFY(old); QCOMPARE(old->source(),p->getObjectAt(2));
        QVERIFY(copy->axis()->id!=old->axis()->id);
        const int layer=p->addEditorLayer(); QVERIFY(p->setObjectsLayer({p->getObjectAt(0)},layer)); QCOMPARE(p->getObjectAt(1)->editorLayerId(),layer);
        QVERIFY(!p->setObjectsLayer({p->getObjectAt(1)},1));
        QVERIFY(p->removeEditorLayer(layer)); QCOMPARE(p->getObjectCount(),2); QCOMPARE(p->symmetryAxes().size(),1);
        QVERIFY(p->undo()); QCOMPARE(p->getObjectCount(),4); QCOMPARE(p->symmetryAxes().size(),2);
        QTemporaryDir temp; QVERIFY2(p->saveToFile(temp.filePath("layers.xml")),qPrintable(p->lastErrorMessage()));
        QVERIFY2(p->loadFromFile(temp.filePath("layers.xml")),qPrintable(p->lastErrorMessage()));
        p->setShowAllLayers(true); QVERIFY(p->removeObjects({0})); QCOMPARE(p->getObjectCount(),2); QCOMPARE(p->symmetryAxes().size(),1);
        QVERIFY(p->undo()); QCOMPARE(p->getObjectCount(),4);
    }
    void numericExpressions() {
        double result = 123;
        const QList<QPair<QString,double>> examples{
            {"2+3*4",14}, {"(1920-80)/2",920}, {"-(-5)+2",7},
            {" 1,5 + .25 ",1.75}, {"=1e2 / 4",25}, {"8/2/2",2},
            {QStringLiteral("6 × 3 − 2 ÷ 4"),17.5}
        };
        for (const auto &example : examples) {
            QVERIFY2(NumericExpression::evaluate(example.first,&result),qPrintable(example.first));
            QCOMPARE(result,example.second);
        }
        for (const auto &invalid : QStringList{"", "(2+3", "2+", "1/0", "0/0", "1e309", "2**3", "1 2", "abc", "1e308*10", QString(70,'(')+"1"+QString(70,')')}) {
            result=123; QVERIFY2(!NumericExpression::evaluate(invalid,&result),qPrintable(invalid)); QCOMPARE(result,123.);
        }
        ExpressionSpinBox spin; spin.setRange(0,1000); spin.setSuffix(" px"); spin.setValue(42); spin.show();
        auto enter=[&](QAbstractSpinBox *field,const QString &text) {
            field->setFocus(); field->selectAll(); QTest::keyClicks(field,text); QTest::keyClick(field,Qt::Key_Return);
        };
        enter(&spin,"(80-20)/2"); QCOMPARE(spin.value(),30); QCOMPARE(spin.text(),QString("30 px"));
        enter(&spin,"10/4"); QCOMPARE(spin.value(),3);
        enter(&spin,"10/0"); QCOMPARE(spin.value(),3);
        enter(&spin,"2000+1"); QCOMPARE(spin.value(),3);
        ExpressionDoubleSpinBox fraction; fraction.setRange(-1000,1000); fraction.setDecimals(3);
        fraction.setPrefix("X: "); fraction.show(); enter(&fraction,"1,5/2"); QCOMPARE(fraction.value(),.75);

        auto *p=ProjectManager::instance(); p->createNewProject("Expressions",640,480,Qt::black); p->addObject("rectangle");
        auto rectangle=p->getObjectAt(0);
        QVERIFY(p->setObjectProperty(rectangle.data(),"X","(100+20)/2"));
        QCOMPARE(dynamic_cast<RectangleObject *>(rectangle.data())->x,60.);
        QVERIFY(!p->setObjectProperty(rectangle.data(),"X","100/0"));
        QCOMPARE(dynamic_cast<RectangleObject *>(rectangle.data())->x,60.);
        QVERIFY(p->undo()); QVERIFY(p->redo());
        QCOMPARE(dynamic_cast<RectangleObject *>(p->getObjectAt(0).data())->x,60.);
        ObjectPropertiesPanel properties; properties.showObjectProperties(0);
        auto *table=properties.findChild<QTableWidget *>(); QVERIFY(table);
        for(int row=0;row<table->rowCount();++row) if(table->item(row,0)->text()=="X") table->item(row,1)->setText("200/2+5");
        QCOMPARE(dynamic_cast<RectangleObject *>(p->getObjectAt(0).data())->x,105.);
        p->addObject("text"); auto text=p->getObjectAt(0);
        QVERIFY(p->setObjectProperty(text.data(),"Текст","123"));
        QVERIFY(p->setObjectProperty(text.data(),"Текст","2+3"));
        QCOMPARE(dynamic_cast<TextObject *>(text.data())->text,QString("2+3"));
        SettingsWindow settings;
        auto *fast=settings.findChild<QSpinBox *>("FastMoveStepSpin"); QVERIFY(fast);
        fast->setValue(37); QVERIFY(QMetaObject::invokeMethod(&settings,"saveSettings")); QCOMPARE(ApplicationSettings::fastMoveStep(),37);
        ApplicationSettings::create().remove("editor/fastMoveStep");
    }
    void pixelNudgingAndRectangleOutline() {
        auto *p=ProjectManager::instance(); p->createNewProject("Nudge",640,480,Qt::black);
        p->addObject("rectangle"); p->addObject("rectangle");
        auto rectangle=[&](int index) { return dynamic_cast<RectangleObject *>(p->getObjectAt(index).data()); };
        auto *a=rectangle(0); auto *b=rectangle(1);
        a->x=50; a->y=60; a->width=100; a->height=50; a->strokeWidth=5; a->strokeColor=Qt::red;
        b->x=200; b->y=80; b->width=30; b->height=40; b->strokeColor=Qt::transparent;
        QCOMPARE(a->getBoundingRect(),QRectF(45,55,110,60));
        const auto params=a->serializeParams(); QCOMPARE(params.value("x0"),50u); QCOMPARE(params.value("w"),100u);
        p->setSnapToGrid(true); p->setSnapToCanvas(true); p->setSnapToObjects(true);
        ViewportPanel viewport; viewport.resize(640,480); viewport.show(); viewport.setSelectedIndexes({0,1}); viewport.setFocus();
        QTest::keyClick(&viewport,Qt::Key_Right); QCOMPARE(a->x,51.); QCOMPARE(b->x,201.);
        ApplicationSettings::create().setValue("editor/fastMoveStep",37);
        QTest::keyClick(&viewport,Qt::Key_Down,Qt::ShiftModifier); QCOMPARE(a->y,97.); QCOMPARE(b->y,117.);
        QVERIFY(p->undo()); a=rectangle(0); b=rectangle(1); QCOMPARE(a->y,60.); QCOMPARE(b->y,80.);
        QVERIFY(p->redo()); a=rectangle(0); QCOMPARE(a->y,97.);
        viewport.setSelectedIndex(0);
        QTest::keyClick(&viewport,Qt::Key_Left,Qt::ShiftModifier); QCOMPARE(a->x,14.);
        QTest::keyClick(&viewport,Qt::Key_Left,Qt::ShiftModifier); QCOMPARE(a->getBoundingRect().left(),0.);
        QTest::keyClick(&viewport,Qt::Key_Down,Qt::ShiftModifier);
        QTest::keyClick(&viewport,Qt::Key_Right,Qt::ControlModifier); QCOMPARE(a->x,5.);
        QVERIFY(p->setObjectSelectionLocked(0,true)); QTest::keyClick(&viewport,Qt::Key_Right); QCOMPARE(a->x,5.);
        QVERIFY(p->setObjectSelectionLocked(0,false)); viewport.setSelectedIndex(0);
        const double ratio=a->width/a->height; a->resizeBy(2|8,55,30,true);
        QVERIFY(qAbs(a->width/a->height-ratio)<1e-9);
        const auto grown=a->getBoundingRect(); a->resizeBy(2|8,0,0,true); QCOMPARE(a->getBoundingRect(),grown);
        a->x=50; a->y=60; a->width=100; a->height=50;
        QTest::mousePress(&viewport,Qt::LeftButton,Qt::NoModifier,QPoint(111,93));
        QMouseEvent move(QEvent::MouseMove,QPointF(-40,700),QPointF(viewport.mapToGlobal(QPoint(-40,700))),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(&viewport,&move); QTest::mouseRelease(&viewport,Qt::LeftButton,Qt::NoModifier,QPoint(-40,700));
        QCOMPARE(a->getBoundingRect().left(),0.); QCOMPARE(a->getBoundingRect().bottom(),480.);
        ApplicationSettings::create().remove("editor/fastMoveStep");
    }
    void pasteAtCursorPreservesGroup() {
        auto *p=ProjectManager::instance(); p->createNewProject("Paste",640,480,Qt::black);
        p->addObject("rectangle"); p->addObject("rectangle");
        for(int i=0;i<2;++i) {
            auto *r=dynamic_cast<RectangleObject *>(p->getObjectAt(i).data());
            r->x=50+i*100; r->y=60+i*20; r->width=40; r->height=30; r->strokeColor=Qt::transparent;
        }
        QVERIFY(p->groupObjects({0,1})>=0); QVERIFY(p->copyObjects({0,1}));
        const auto pasted=p->pasteObjects(QPointF(400,300)); QCOMPARE(pasted,(QList<int>{0,1}));
        auto a=p->getObjectAt(0)->getBoundingRect(), b=p->getObjectAt(1)->getBoundingRect();
        QCOMPARE(b.topLeft()-a.topLeft(),QPointF(100,20)); QCOMPARE(a.united(b).center(),QPointF(400,300));
        QCOMPARE(p->groupMembersForObject(0),(QList<int>{0,1}));
        QVERIFY(p->undo()); QCOMPARE(p->getObjectCount(),2); QVERIFY(p->redo()); QCOMPARE(p->getObjectCount(),4);
        p->pasteObjects(QPointF(0,480)); a=p->getObjectAt(0)->getBoundingRect(); b=p->getObjectAt(1)->getBoundingRect();
        QCOMPARE(b.topLeft()-a.topLeft(),QPointF(100,20)); QCOMPARE(a.united(b).left(),0.); QCOMPARE(a.united(b).bottom(),480.);
        ViewportPanel viewport; viewport.resize(640,480); viewport.show(); QTest::qWait(5);
        const QPoint oldCursor=QCursor::pos(); const auto cursorGuard=qScopeGuard([&] { QCursor::setPos(oldCursor); });
        auto state=p->editorViewState(); state.scale=2; state.offset=QPointF(30,-20); p->setEditorViewState(state);
        const QPoint target(350,220); QCursor::setPos(viewport.mapToGlobal(target));
        const auto position=viewport.pastePosition(); QVERIFY(QLineF(position,QPointF(320,240)).length()<1.);
        p->pasteObjects(position); a=p->getObjectAt(0)->getBoundingRect(); b=p->getObjectAt(1)->getBoundingRect();
        QVERIFY(QLineF(a.united(b).center(),position).length()<1.);
        MainWindow window; window.show(); window.activateWindow(); QTest::qWait(10);
        auto *canvas=window.findChild<ViewportPanel *>(); QVERIFY(canvas); canvas->setFocus();
        QCursor::setPos(canvas->mapToGlobal(canvas->rect().center()));
        const auto expectedCenter=canvas->pastePosition(); const int count=p->getObjectCount();
        QTest::keySequence(canvas,QKeySequence::Paste); QCOMPARE(p->getObjectCount(),count+2);
        a=p->getObjectAt(0)->getBoundingRect(); b=p->getObjectAt(1)->getBoundingRect();
        QVERIFY(QLineF(a.united(b).center(),expectedCenter).length()<1.);
    }
    void aviaHorizonRollMatchesVerilog() {
        auto *p = ProjectManager::instance();
        QVERIFY(p->createNewProject("Horizon", 160, 120, Qt::black));
        QCOMPARE(p->addObject("aviahorizont"), 0);
        auto *horizon = dynamic_cast<AviaHorizonObject *>(p->getObjectAt(0).data()); QVERIFY(horizon);
        const auto schema = FpgaSchemaRegistry::instance()->buildSchema("aviahorizont");
        const struct { int degrees, sn, cs; } cases[] = {
            {30, -32768, 56756}, {-30, 32768, 56756}, {0, 0, 65536},
            {90, -65536, 0}, {-90, 65536, 0}, {135, -46341, -46341},
            {-150, 32768, -56756}, {180, 0, -65536}
        };
        for (const auto &c : cases) {
            QVERIFY(p->setObjectProperty(horizon, "Угол (°)", QString::number(c.degrees)));
            QString error;
            const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error);
            QVERIFY2(bundle.document.isValid(), qPrintable(error));
            QCOMPARE(bundle.packets.size(), 1);
            const auto bytes = FpgaUartTransport::sceneBytes(bundle);
            QCOMPARE(bytes.size(), 34);
            QCOMPARE(bytes.at(6), char(0x03));
            const auto word = QString::fromLatin1(bytes.mid(11, 19).toHex().toUpper());
            QCOMPARE(word, p->buildCompiledFpgaXml().elementsByTagName("init").at(0).toElement().text().toUpper());
            const int sn = BitParser::extractSigned(word, 101, 18);
            const int cs = BitParser::extractSigned(word, 119, 18);
            QCOMPARE(sn, c.sn); QCOMPARE(cs, c.cs);
            AviaHorizonObject restored; restored.parse(word, schema);
            QVERIFY(qAbs(restored.getAngleDegrees() - c.degrees) < 0.001);

            QImage canvas(160, 120, QImage::Format_ARGB32); canvas.fill(Qt::black);
            { QPainter painter(&canvas); horizon->draw(painter); }
            FpgaSimulator simulator; simulator.loadBundle(bundle);
            const auto frame = simulator.renderFrame();
            // Сравниваем с AVIAGORIZONT.v по обе стороны линии, вне её сглаженных краёв.
            for (const QPoint offset : {QPoint(45, 11), QPoint(-45, -11), QPoint(-11, 45), QPoint(11, -45)}) {
                const int yr = offset.x() * sn + offset.y() * cs;
                const QColor expected = yr < 0 ? horizon->skyColor : horizon->earthColor;
                const QPoint pixel = QPoint(80, 60) + offset;
                QCOMPARE(canvas.pixelColor(pixel), expected);
                QCOMPARE(frame.pixelColor(pixel), expected);
            }
        }
    }
    void aviaHorizonLegacyProject() {
        auto *p = ProjectManager::instance(); QTemporaryDir temp;
        const QString path = temp.filePath("horizon.xml");
        QVERIFY(p->createNewProject("Horizon", 640, 480, Qt::black));
        QCOMPARE(p->addObject("aviahorizont"), 0);
        QVERIFY(p->setObjectProperty(p->getObjectAt(0).data(), "Угол (°)", "30"));
        const auto expected = p->buildCompiledFpgaXml().toByteArray();
        QVERIFY(p->saveToFile(path));
        QDomDocument old; QString error;
        QVERIFY(ProjectXmlFile::read(path, &old, &error));
        auto meta = old.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object");
        meta.removeAttribute("roll-convention");
        auto init = old.elementsByTagName("init").at(0).toElement();
        QString word = init.text();
        BitParser::inject(word, 101, 18, 32768); // Старый редактор сохранял +sin(30°).
        init.firstChild().setNodeValue(word);
        if (old.firstChild().isProcessingInstruction()) old.removeChild(old.firstChild());
        QVERIFY(ProjectXmlFile::write(path, old, &error));
        for (int pass = 0; pass < 2; ++pass) {
            QVERIFY2(p->loadFromFile(path), qPrintable(p->lastErrorMessage()));
            const auto *horizon = dynamic_cast<AviaHorizonObject *>(p->getObjectAt(0).data()); QVERIFY(horizon);
            QVERIFY(qAbs(horizon->getAngleDegrees() - 30.) < 0.001);
            QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), expected);
            QVERIFY(p->saveToFile(path));
        }
    }
    void gridAboveScene() {
        auto *p=ProjectManager::instance(); p->createNewProject("Grid overlay",640,480,Qt::black);
        p->addObject("aviahorizont"); p->addObject("rectangle");
        auto *r=dynamic_cast<RectangleObject *>(p->getObjectAt(0).data());
        r->x=50; r->y=50; r->width=120; r->height=100; r->fillColor=Qt::green;
        ViewportPanel viewport; viewport.resize(640,480); viewport.show(); QTest::qWait(5);
        auto capture=[&]() { QImage image(viewport.size(),QImage::Format_ARGB32); image.fill(Qt::transparent); viewport.render(&image); return image; };
        p->setShowGrid(false); const auto plain=capture();
        p->setShowGrid(true); const auto gridded=capture();
        // Вертикальные линии X=100 и X=300: поверх прямоугольника и авиагоризонта.
        for(int x:{111,301}) {
            bool changed=false;
            for(int dx=-1;dx<=1;++dx) if(plain.pixel(x+dx,120)!=gridded.pixel(x+dx,120)) changed=true;
            QVERIFY(changed);
        }
        gridded.save(QCoreApplication::applicationDirPath()+"/grid-overlay.png");
    }
    void editorProjectRoundTrip() {
        auto *p = ProjectManager::instance();
        QTemporaryDir temp;
        auto settings = ApplicationSettings::create();
        const QStringList keys{"gridStep", "gridColor", "snapCanvasGuideColor", "snapGridGuideColor", "snapObjectGuideColor"};
        QMap<QString, QVariant> previous;
        for (const auto &key : keys) previous.insert(key, settings.value(key));
        settings.setValue("gridStep", 27); settings.setValue("gridColor", "#53667788");
        settings.setValue("snapCanvasGuideColor", "#aaff5c7a"); settings.setValue("snapGridGuideColor", "#bb56d3ff"); settings.setValue("snapObjectGuideColor", "#ccffca58");
        p->createNewProject("Кадр 汉字", 1024, 768, QColor("#80abcdef"));
        for (const auto &type : {"rectangle_a", "dashline", "RibonScale", "aviahorizont", "staticgroup", "rotationobject", "layer3d", "text"}) QVERIFY(p->addObject(type) >= 0);
        RectangleObject *rectangle = nullptr;
        for (const auto &object : p->getObjects()) {
            if (auto *v = dynamic_cast<RectangleObject *>(object.data())) {
                rectangle = v; v->x = 35.25; v->y = 48.125; v->width = 126.12345678901234; v->height = 73.75;
                v->fillColor = QColor("#80f35c7a"); v->strokeColor = QColor("#8066ccff"); v->strokeWidth = 3.625; v->alpha = 128; v->explicitAlpha = true;
            } else if (auto *v = dynamic_cast<DashedLineObject *>(object.data())) { v->x0 = 25.125; v->y1 = 75.375; v->dashPhase = 3; }
            else if (auto *v = dynamic_cast<RibbonScaleObject *>(object.data())) { v->yStart = 16.125; v->left = 35.875; }
            else if (auto *v = dynamic_cast<AviaHorizonObject *>(object.data())) { v->lineWidth = 2.875; v->sinVal = 1234.25; v->cosVal = 65500.5; }
            else if (auto *v = dynamic_cast<RotationObject *>(object.data())) { v->left = 40.125; v->top = 50.25; v->xRot = 100.375; v->sinVal = 0.125; }
            else if (auto *v = dynamic_cast<TextObject *>(object.data())) {
                QVERIFY(v->setObjectProperty("Текст", "AV\nЯ α")); v->exportAlphabetGroups = {"digits", "latin_upper", "cyrillic_upper"};
                v->extraCharacters = "α°+-/";
            }
        }
        QVERIFY(rectangle);
        p->threeDViewObject()->setLeftAnchored(true);
        QVERIFY(p->setAircraftState(123.25, 345.5, 1000.75, 31.15, 1009));
        const QString init = p->threeDViewObject()->serializeInit();
        const int imagesLayer = p->addEditorLayer(); QVERIFY(p->renameEditorLayer(imagesLayer, "Изображения <&> 汉字"));
        QVERIFY(p->setEditorLayerColor(imagesLayer, QColor("#8bdff2")));
        QImage source(12, 9, QImage::Format_ARGB32); source.fill(Qt::red); source.setPixelColor(0, 0, Qt::green);
        const auto raster = temp.filePath("source.png"); QVERIFY(source.save(raster));
        QVERIFY(p->importImage(raster) >= 0);
        auto *image = dynamic_cast<ImageObject *>(p->getObjectAt(0).data()); QVERIFY(image);
        image->x = 100.125; image->width = 37.625;
        auto colors = image->colorLayers(); QVERIFY(!colors.isEmpty()); colors[0].autoMaskColor = false; colors[0].maskColor = QColor("#00c8f0"); image->setColorLayers(colors);
        QVERIFY(p->copyObjects({0})); QCOMPARE(p->pasteObjects().size(), 1);
        const QByteArray svg("<svg xmlns='http://www.w3.org/2000/svg' width='12' height='9'><rect width='12' height='9' fill='#ffca58'/></svg>");
        const auto vector = temp.filePath("source.svg"); QFile svgFile(vector); QVERIFY(svgFile.open(QIODevice::WriteOnly)); svgFile.write(svg); svgFile.close();
        QVERIFY(p->importImage(vector, true) >= 0);
        dynamic_cast<ImageObject *>(p->getObjectAt(0).data())->rotationDegrees = 37.125;
        const int emptyLayer = p->addEditorLayer(); QVERIFY(p->renameEditorLayer(emptyLayer, "Пустой"));
        const int group = p->groupObjects({0, 1, 3}); QVERIFY(group >= 0); QVERIFY(p->renameGroup(group, "Приборы <&> 🚀"));
        for (int i = 0; i < p->getObjectCount(); ++i) {
            auto object = p->getObjectAt(i);
            object->setCustomName(QString("Объект %1 <&> 🚀 汉字").arg(i));
            object->setViewVisible(i % 2 == 0); object->setSelectionLocked(i % 3 == 0);
            object->setResizeLocked(i % 3 == 1); object->setImportedHardwareObject(i % 4 == 0);
            object->setEditRestrictionHint(QString("Ограничение %1").arg(i));
        }
        QVERIFY(p->setObjectExportEnabled(0, false)); // Исходный SVG обязан остаться в проекте.
        p->setActiveLayer(imagesLayer); p->setShowAllLayers(true);
        p->setShowGrid(true); p->setSnapToCanvas(false); p->setSnapToGrid(true); p->setSnapToObjects(true);
        p->setEditorViewState({2.375, QPointF(-47.5, 28.125), true, true});
        const auto original = p->getObjects(); const auto hardware = p->buildCompiledFpgaXml().toByteArray();
        QString error; const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(bundle.document.isValid(), qPrintable(error));
        const auto bytes = FpgaUartTransport::sceneBytes(bundle);
        auto render = [p]() {
            QImage frame(1024, 768, QImage::Format_ARGB32); frame.fill(p->getBackgroundColor()); QPainter painter(&frame);
            for (auto it = p->getObjects().crbegin(); it != p->getObjects().crend(); ++it) if ((*it)->isViewVisible()) (*it)->draw(painter);
            return frame;
        };
        const auto file = temp.filePath("project.xml"); QVERIFY2(p->saveToFile(file), qPrintable(p->lastErrorMessage()));
        QFile saved(file); QVERIFY(saved.open(QIODevice::ReadOnly)); const auto savedBytes = saved.readAll(); saved.close();
        QVERIFY(savedBytes.startsWith("<?xml version='1.0' encoding='windows-1251'?>"));
        QDomDocument document; QVERIFY(document.setContent(savedBytes));
        const auto editor = document.documentElement().firstChildElement("editor"); QVERIFY(!editor.isNull()); QVERIFY(!editor.hasAttribute("version"));
        QDomDocument savedHardware;
        savedHardware.appendChild(savedHardware.importNode(document.documentElement(), true));
        savedHardware.documentElement().removeChild(savedHardware.documentElement().firstChildElement("editor"));
        QCOMPARE(savedHardware.toByteArray(), hardware); // Единственное дополнение к прежнему аппаратному XML — <editor>.
        const auto resources = editor.firstChildElement("resources"); QSet<QString> hashes; int binaries = 0;
        for (auto n = resources.firstChildElement("binary"); !n.isNull(); n = n.nextSiblingElement("binary")) { ++binaries; QVERIFY(!hashes.contains(n.attribute("sha256"))); hashes.insert(n.attribute("sha256")); }
        QVERIFY(binaries > 0);
        QFile::remove(raster); QFile::remove(vector);
        settings.setValue("gridStep", 3); p->createNewProject("Другой", 320, 240, Qt::black);
        MainWindow window; QTest::qWait(5);
        SettingsWindow projectSettings; projectSettings.show(); QTest::qWait(5);
        QCOMPARE(projectSettings.findChild<QSpinBox *>("GridStepSpin")->value(), 3); projectSettings.hide();
        QVERIFY2(p->loadFromFile(file), qPrintable(p->lastErrorMessage()));
        projectSettings.show(); QTest::qWait(5);
        QCOMPARE(projectSettings.findChild<QSpinBox *>("GridStepSpin")->value(), 27); projectSettings.hide();
        QCOMPARE(p->getObjects().size(), original.size()); QCOMPARE(p->editorLayers().size(), 3); QCOMPARE(p->layerObjectCount(emptyLayer), 0);
        QCOMPARE(p->activeLayerId(), imagesLayer); QVERIFY(p->showAllLayers()); QCOMPARE(p->groupMembers(group), (QList<int>{0, 1, 3}));
        QCOMPARE(p->groupName(group), QString("Приборы <&> 🚀"));
        for (int i = 0; i < original.size(); ++i) {
            const auto restored = p->getObjectAt(i); const auto before = original[i];
            QCOMPARE(restored->getTypeName(), before->getTypeName());
            if (!before->isExportEnabled()) {
                auto expected = before->getProperties();
                for (auto &property : expected) if (property.first == "Источник") property.second.clear();
                QCOMPARE(restored->getProperties(), expected);
            }
            QCOMPARE(restored->customName(), before->customName()); QCOMPARE(restored->editorLayerId(), before->editorLayerId());
            QCOMPARE(restored->isViewVisible(), before->isViewVisible()); QCOMPARE(restored->isSelectionLocked(), before->isSelectionLocked());
            QCOMPARE(restored->isExportEnabled(), before->isExportEnabled()); QCOMPARE(restored->isResizeLocked(), before->isResizeLocked());
            QCOMPARE(restored->isImportedHardwareObject(), before->isImportedHardwareObject()); QCOMPARE(restored->editRestrictionHint(), before->editRestrictionHint());
            if (auto *v = dynamic_cast<ImageObject *>(restored.data())) {
                QVERIFY(v->sourceName.isEmpty());
                if (!before->isExportEnabled()) QCOMPARE(v->sourcePayload(), dynamic_cast<ImageObject *>(before.data())->sourcePayload());
            }
            if (auto *v = dynamic_cast<RectangleObject *>(restored.data())) { QCOMPARE(v->x, 35.0); QCOMPARE(v->width, 126.0); QCOMPARE(v->strokeWidth, 3.0); QCOMPARE(v->alpha, 128); }
        }
        QCOMPARE(p->getBackgroundColor(), QColor("#80abcdef")); QCOMPARE(p->gridStep(), 27); QCOMPARE(p->gridColor(), QColor("#53667788"));
        QCOMPARE(p->snapCanvasGuideColor(), QColor("#aaff5c7a")); QCOMPARE(p->snapGridGuideColor(), QColor("#bb56d3ff")); QCOMPARE(p->snapObjectGuideColor(), QColor("#ccffca58"));
        QVERIFY(p->showGrid()); QVERIFY(!p->snapToCanvas()); QVERIFY(p->snapToGrid()); QVERIFY(p->snapToObjects());
        QCOMPARE(p->editorViewState().offset, QPointF(-47.5, 28.125)); QCOMPARE(window.findChild<ViewportPanel *>()->getScale(), 2.375);
        QVERIFY(!window.findChild<QAction *>("ExportFpgaXmlAction"));
        QVERIFY(window.findChild<QAction *>("ProportionalResizeAction")->isChecked()); QVERIFY(window.findChild<QAction *>("SteppedRotationAction")->isChecked());
        QCOMPARE(p->threeDViewObject()->serializeInit(), init); QVERIFY(p->threeDViewObject()->isLeftAnchored());
        // Редакторская геометрия теперь восстанавливается с точностью init.
        const auto canonicalPreview = render();
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), hardware);
        QCOMPARE(FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)), bytes);
        QVERIFY2(p->saveToFile(file), qPrintable(p->lastErrorMessage()));
        QVERIFY(saved.open(QIODevice::ReadOnly)); const auto canonicalBytes = saved.readAll(); saved.close();
        QVERIFY2(p->loadFromFile(file), qPrintable(p->lastErrorMessage()));
        QCOMPARE(render(), canonicalPreview);
        QVERIFY(p->saveToFile(file)); QVERIFY(saved.open(QIODevice::ReadOnly)); QCOMPARE(saved.readAll(), canonicalBytes); saved.close();
        QVERIFY(p->renameGroup(group, "После открытия")); QVERIFY(p->undo()); QCOMPARE(p->groupName(group), QString("Приборы <&> 🚀"));
        for (const auto &key : keys) { if (previous.value(key).isValid()) settings.setValue(key, previous.value(key)); else settings.remove(key); }
        p->createNewProject("Done", 640, 480, Qt::black);
    }
    void editorProjectFontAtlasAndWhitespace() {
        auto *p = ProjectManager::instance(); QTemporaryDir temp;
        QString error;
        const auto source = FpgaCompiledDocument::fromDomDocument(textFixture(), &error);
        QVERIFY2(source.isValid(), qPrintable(error));
        p->createNewProject("Font atlas", 80, 50, BitParser::parseColor(0x203040)); p->addObject("text");
        auto *text = dynamic_cast<TextObject *>(p->getObjectAt(0).data()); QVERIFY(text);
        text->text = "AVA A"; text->setFontAtlas(source.fonts.value(0), true); text->setResizeLocked(true);
        const auto font = text->fontAtlas(); const auto props = text->getProperties();
        const auto project = temp.filePath("native.xml"); QVERIFY2(p->saveToFile(project), qPrintable(p->lastErrorMessage()));
        QFile native(project); QVERIFY(native.open(QIODevice::ReadOnly)); const auto originalNative = native.readAll(); native.close();
        QVERIFY2(p->loadFromFile(project), qPrintable(p->lastErrorMessage()));
        text = dynamic_cast<TextObject *>(p->getObjectAt(0).data()); QVERIFY(text && text->hasFontAtlas());
        QCOMPARE(text->getProperties(), props); QCOMPARE(text->fontAtlas().maskData, font.maskData); QCOMPARE(text->fontAtlas().kerningPairs, font.kerningPairs);
        QCOMPARE(text->fontAtlas().glyphOrder, font.glyphOrder); QVERIFY(text->restrictedAtlasEditing); QVERIFY(text->isResizeLocked());
        QVERIFY(p->saveToFile(project)); QVERIFY(native.open(QIODevice::ReadOnly)); QCOMPARE(native.readAll(), originalNative); native.close();
        p->createNewProject("Whitespace", 640, 480, Qt::black); p->addObject("text");
        text = dynamic_cast<TextObject *>(p->getObjectAt(0).data());
        const QString whitespace = "  \r\n\t "; QVERIFY(text->setObjectProperty("Текст", whitespace));
        p->setObjectExportEnabled(0, false);
        QVERIFY2(p->saveToFile(project), qPrintable(p->lastErrorMessage())); QVERIFY2(p->loadFromFile(project), qPrintable(p->lastErrorMessage()));
        QCOMPARE(dynamic_cast<TextObject *>(p->getObjectAt(0).data())->text, whitespace);
        QCOMPARE(p->getObjectCount(), 1); QVERIFY(!p->getObjectAt(0)->isExportEnabled());
    }
    void editorProjectRejectsCorruptMetadataAtomically() {
        auto *p = ProjectManager::instance(); QTemporaryDir temp;
        p->createNewProject("Keep", 640, 480, Qt::black); p->addObject("rectangle"); p->addObject("staticgroup");
        p->groupObjects({0, 1}); p->addEditorLayer();
        const auto file = temp.filePath("project.xml"); QVERIFY2(p->saveToFile(file), qPrintable(p->lastErrorMessage()));
        QFile saved(file); QVERIFY(saved.open(QIODevice::ReadOnly)); QDomDocument source; QVERIFY(source.setContent(saved.readAll())); saved.close();
        QVERIFY(p->renameObject(0, "Keep current"));
        const auto objects = p->getObjects(); const auto path = p->getFilePath();
        using Mutator = std::function<void(QDomElement)>;
        const QList<Mutator> changes = {
            [](auto e) { e.firstChildElement("layers").setAttribute("active-id", "99999"); },
            [](auto e) { e.firstChildElement("workspace").firstChildElement("view").setAttribute("scale", "nan"); },
            [](auto e) { e.firstChildElement("scene").firstChildElement("object").setAttribute("layer-id", "99999"); },
            [](auto e) { e.firstChildElement("scene").firstChildElement("object").setAttribute("type", "unknown"); },
            [](auto e) { auto first = e.firstChildElement("scene").firstChildElement("object"); first.nextSiblingElement("object").setAttribute("id", first.attribute("id")); },
            [](auto e) { e.firstChildElement("groups").firstChildElement("group").firstChildElement("member").setAttribute("ref", "missing"); },
            [](auto e) { e.firstChildElement("scene").firstChildElement("object").setAttribute("hardware-index", "99999"); },
            [](auto e) { e.removeChild(e.firstChildElement("workspace")); },
            [](auto e) { e.parentNode().appendChild(e.cloneNode(true)); },
            [](auto e) { e.parentNode().removeChild(e); }
        };
        for (int i = 0; i < changes.size(); ++i) {
            auto doc = source.cloneNode(true).toDocument(); changes[i](doc.documentElement().firstChildElement("editor"));
            const auto bad = temp.filePath(QString("bad-%1.xml").arg(i)); QFile out(bad); QVERIFY(out.open(QIODevice::WriteOnly)); out.write(doc.toByteArray()); out.close();
            QVERIFY2(!p->loadFromFile(bad), qPrintable(QString::number(i))); QVERIFY(!p->lastErrorMessage().isEmpty());
            QCOMPARE(p->getObjects(), objects); QCOMPARE(p->getFilePath(), path); QCOMPARE(p->getObjectAt(0)->customName(), QString("Keep current")); QVERIFY(p->canUndo());
        }
    }
    void editorLayerLifecycle() {
        auto *p = ProjectManager::instance();
        p->createNewProject("Layers", 640, 480, Qt::black);
        QCOMPARE(p->editorLayers().size(), 1);
        QVERIFY(!p->removeEditorLayer(1));
        p->addObject("rectangle");
        auto bottom = p->getObjectAt(0);
        const int layer = p->addEditorLayer();
        QVERIFY(layer != 1); QCOMPARE(p->activeLayerId(), layer);
        p->addObject("dashline");
        auto top = p->getObjectAt(0);
        QCOMPARE(top->editorLayerId(), layer); QCOMPARE(bottom->editorLayerId(), 1);
        const auto xml = p->buildCompiledFpgaXml().toByteArray();
        QVERIFY(p->renameEditorLayer(layer, "Индикация"));
        QVERIFY(!p->renameEditorLayer(1, "  Индикация  "));
        QVERIFY(!p->renameEditorLayer(1, "   "));
        QVERIFY(p->setEditorLayerColor(layer, QColor("#8bdff2")));
        QVERIFY(p->undo()); QCOMPARE(p->editorLayerColor(layer), QColor("#ff5c7a"));
        QVERIFY(p->undo()); QCOMPARE(p->editorLayerName(layer), QString("Слой 2"));
        QVERIFY(p->redo()); QCOMPARE(p->editorLayerName(layer), QString("Индикация"));
        QVERIFY(p->redo()); QCOMPARE(p->editorLayerColor(layer), QColor("#8bdff2"));
        top = p->getObjectAt(0); bottom = p->getObjectAt(1);
        p->setActiveLayer(1);
        QVERIFY(p->isObjectVisibleInEditor(bottom.data()));
        QVERIFY(!p->isObjectVisibleInEditor(top.data()));
        p->setShowAllLayers(true);
        QVERIFY(p->isObjectVisibleInEditor(top.data()));
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), xml);
        QVERIFY(p->setObjectsLayer({bottom}, layer));
        QCOMPARE(p->layerObjectCount(layer), 2);
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), xml);
        QVERIFY(p->undo()); QCOMPARE(p->layerObjectCount(1), 1);
        QVERIFY(p->redo()); QCOMPARE(p->layerObjectCount(layer), 2);
        const int duplicate = p->duplicateEditorLayer(layer);
        QVERIFY(duplicate > layer); QCOMPARE(p->layerObjectCount(duplicate), 2);
        QCOMPARE(p->getObjectCount(), 4);
        QCOMPARE(p->getObjectAt(0)->getTypeName(), p->getObjectAt(2)->getTypeName());
        QCOMPARE(p->getObjectAt(0)->getBoundingRect(), p->getObjectAt(2)->getBoundingRect());
        const auto order = p->getObjects();
        QVERIFY(p->mergeEditorLayer(duplicate, 1));
        QCOMPARE(p->getObjects(), order); QCOMPARE(p->layerObjectCount(1), 2);
        QVERIFY(!p->hasEditorLayer(duplicate));
        QVERIFY(p->undo()); QVERIFY(p->hasEditorLayer(duplicate));
        QVERIFY(p->removeEditorLayer(duplicate)); QCOMPARE(p->getObjectCount(), 2);
        QVERIFY(p->undo()); QCOMPARE(p->getObjectCount(), 4);
        QVERIFY(p->redo()); QCOMPARE(p->getObjectCount(), 2);
        QTemporaryDir temp;
        const auto file = temp.filePath("layers.xml");
        const auto layers = p->editorLayers(); const int activeLayer = p->activeLayerId();
        QList<int> objectLayers; for (const auto &object : p->getObjects()) objectLayers.append(object->editorLayerId());
        QVERIFY(p->saveToFile(file)); QVERIFY(p->loadFromFile(file));
        QCOMPARE(p->editorLayers().size(), layers.size()); QCOMPARE(p->activeLayerId(), activeLayer);
        for (int i = 0; i < p->getObjectCount(); ++i) QCOMPARE(p->getObjectAt(i)->editorLayerId(), objectLayers[i]);
    }
    void mergeMultipleEditorLayers() {
        auto *p = ProjectManager::instance();
        p->createNewProject("Multi layer merge", 640, 480, Qt::black);
        p->addObject("rectangle");
        const int second = p->addEditorLayer(); p->addObject("rectangle");
        const int target = p->addEditorLayer(); p->addObject("dashline");
        const int untouched = p->addEditorLayer(); p->addObject("rectangle");
        QVERIFY(p->renameEditorLayer(target, "Индикация"));
        QVERIFY(p->setEditorLayerColor(target, QColor("#8bdff2")));
        p->groupObjects({1, 2});
        const auto objects = p->getObjects();
        const auto groups = p->objectGroups();
        const auto xml = p->buildCompiledFpgaXml().toByteArray();
        QSignalSpy changed(p, &ProjectManager::projectChanged);
        QVERIFY(!p->mergeEditorLayers({1, second, -1}, target));
        QVERIFY(!p->mergeEditorLayers({target, target}, target));
        QVERIFY(!p->mergeEditorLayers({1, second}, target));
        QVERIFY(changed.isEmpty()); QCOMPARE(p->editorLayers().size(), 4);
        QVERIFY(p->mergeEditorLayers({target, 1, second, second}, target));
        QCOMPARE(changed.size(), 1); QCOMPARE(p->editorLayers().size(), 2);
        QCOMPARE(p->activeLayerId(), target); QCOMPARE(p->layerObjectCount(target), 3);
        QCOMPARE(p->layerObjectCount(untouched), 1); QCOMPARE(p->getObjects(), objects);
        QCOMPARE(p->editorLayerName(target), QString("Индикация"));
        QCOMPARE(p->editorLayerColor(target), QColor("#8bdff2"));
        QCOMPARE(p->objectGroups().first().members, groups.first().members);
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), xml);
        QVERIFY(p->undo()); QCOMPARE(p->editorLayers().size(), 4);
        QCOMPARE(p->layerObjectCount(1), 1); QCOMPARE(p->layerObjectCount(second), 1); QCOMPARE(p->layerObjectCount(target), 1);
        QVERIFY(p->redo()); QCOMPARE(p->editorLayers().size(), 2); QCOMPARE(p->layerObjectCount(target), 3);
    }
    void layersMultiSelectionAndMerge() {
        auto *p = ProjectManager::instance();
        p->createNewProject("Layer selection", 640, 480, Qt::black);
        QList<int> ids{1}; p->addObject("rectangle");
        for (int i = 0; i < 4; ++i) { ids.append(p->addEditorLayer()); p->addObject("rectangle"); }
        LayersPanel panel; panel.resize(440, 300); panel.show(); QTest::qWait(5);
        auto nameFor = [&panel](int id) -> QLineEdit * {
            for (auto *name : panel.findChildren<QLineEdit *>("LayerNameEdit"))
                if (name->property("layerId").toInt() == id) return name;
            return nullptr;
        };
        auto selected = [&panel]() {
            QSet<int> ids;
            for (auto *row : panel.findChildren<QWidget *>("LayerRow"))
                if (row->property("selected").toBool()) ids.insert(row->property("layerId").toInt());
            return ids;
        };
        auto click = [&](int index, Qt::KeyboardModifiers modifiers = {}) {
            auto *name = nameFor(ids[index]); QVERIFY(name);
            QTest::mouseClick(name, Qt::LeftButton, modifiers);
        };
        auto *scroll = panel.findChild<QScrollArea *>("LayersScrollArea"); QVERIFY(scroll);
        QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
        for (auto *button : scroll->findChildren<QToolButton *>()) {
            const int x = button->mapTo(scroll->viewport(), QPoint()).x();
            QVERIFY(x >= 0); QVERIFY(x + button->width() <= scroll->viewport()->width());
            QCOMPARE(button->size(), QSize(44, 44));
            if (button->objectName() != "LayerColorButton") QCOMPARE(button->iconSize(), QSize(28, 28));
        }
        click(0); QCOMPARE(selected(), QSet<int>{ids[0]});
        auto *merge = nameFor(ids[0])->parentWidget()->findChild<QToolButton *>("MergeLayerButton");
        QVERIFY(merge); QVERIFY(!merge->isEnabled());
        click(2, Qt::ControlModifier); QCOMPARE(selected(), (QSet<int>{ids[0], ids[2]}));
        QCOMPARE(p->activeLayerId(), ids[2]); QVERIFY(merge->isEnabled());
        QVERIFY(!nameFor(ids[1])->parentWidget()->findChild<QToolButton *>("MergeLayerButton")->isEnabled());
        click(1, Qt::MetaModifier); QCOMPARE(selected().size(), 3);
        click(1, Qt::ControlModifier); QCOMPARE(selected(), (QSet<int>{ids[0], ids[2]}));
        QVERIFY(selected().contains(p->activeLayerId()));
        click(0); click(3, Qt::ShiftModifier);
        QCOMPARE(selected(), (QSet<int>{ids[0], ids[1], ids[2], ids[3]}));
        QCOMPARE(p->activeLayerId(), ids[3]);
        p->setShowAllLayers(true); QCOMPARE(selected().size(), 4);
        panel.refreshLayers(); QCOMPARE(selected().size(), 4);
        scroll->verticalScrollBar()->setValue(0);
        panel.grab().save(QCoreApplication::applicationDirPath() + "/layers-multiselection.png");
        merge = nameFor(ids[3])->parentWidget()->findChild<QToolButton *>("MergeLayerButton"); QVERIFY(merge && merge->isEnabled());
        QSignalSpy changed(p, &ProjectManager::projectChanged);
        merge->click();
        QVERIFY(!QApplication::activeModalWidget());
        QCOMPARE(changed.size(), 1); QCOMPARE(p->editorLayers().size(), 2);
        QCOMPARE(p->activeLayerId(), ids[3]); QCOMPARE(p->layerObjectCount(ids[3]), 4);
        QTest::qWait(5); QCOMPARE(selected(), QSet<int>{ids[3]});
        QVERIFY(p->undo()); QCOMPARE(p->editorLayers().size(), 5);
        QVERIFY(p->redo()); QCOMPARE(p->editorLayers().size(), 2);
        QTest::qWait(5);
        p->setActiveLayer(ids[4]); QCOMPARE(selected(), QSet<int>{ids[4]});
        // A normal click selects; a double click or F2 edits the name.
        auto *name = nameFor(ids[4]); QVERIFY(name && name->isReadOnly());
        QTest::mouseDClick(name, Qt::LeftButton); QVERIFY(!name->isReadOnly());
        name->setText("Переименованный"); QTest::keyClick(name, Qt::Key_Return);
        QCOMPARE(p->editorLayerName(ids[4]), QString("Переименованный"));
        QTest::qWait(5); name = nameFor(ids[4]); QVERIFY(name && name->isReadOnly());
        QTest::keyClick(name, Qt::Key_F2); name->setText("Отменить"); QTest::keyClick(name, Qt::Key_Escape);
        QCOMPARE(name->text(), QString("Переименованный")); QVERIFY(name->isReadOnly());
        p->createNewProject("Reset", 640, 480, Qt::black);
        QCOMPARE(selected(), QSet<int>{1});
    }
    void editorLayerGroupsAndClipboard() {
        auto *p = ProjectManager::instance();
        p->createNewProject("Groups", 640, 480, Qt::black);
        p->addObject("rectangle"); p->addObject("rectangle");
        const int group = p->groupObjects({0, 1}); QVERIFY(group >= 0);
        QVERIFY(p->copyObjects({0, 1}));
        const int layer = p->addEditorLayer();
        const auto pasted = p->pasteObjects(); QCOMPARE(pasted.size(), 2);
        for (int index : pasted) QCOMPARE(p->getObjectAt(index)->editorLayerId(), layer);
        const int duplicate = p->duplicateEditorLayer(layer); QVERIFY(duplicate > layer);
        QCOMPARE(p->objectGroups().size(), 3);
        QVERIFY(p->removeEditorLayer(layer)); QCOMPARE(p->objectGroups().size(), 2);
        for (const auto &g : p->objectGroups()) {
            QCOMPARE(g.members.size(), 2);
            for (int index : g.members) QVERIFY(p->getObjectAt(index));
            QCOMPARE(p->getObjectAt(g.members[0])->editorLayerId(), p->getObjectAt(g.members[1])->editorLayerId());
        }
        QVERIFY(p->undo()); QCOMPARE(p->objectGroups().size(), 3);
        p->createNewProject("3D", 1920, 1080, Qt::black); p->addObject("layer3d");
        QVERIFY(p->duplicateEditorLayer(1) < 0);
        QCOMPARE(p->editorLayers().size(), 1); QCOMPARE(p->getObjectCount(), 1);
    }
    void layerSelectionAndProperties() {
        auto *p = ProjectManager::instance();
        p->createNewProject("Selection", 640, 480, Qt::black);
        p->addObject("rectangle"); auto first = p->getObjectAt(0);
        const int layer = p->addEditorLayer();
        p->addObject("rectangle"); auto second = p->getObjectAt(0);
        ViewportPanel viewport;
        viewport.setSelectedIndexes({0, 1}); QCOMPARE(viewport.getSelectedIndexes(), QList<int>{0});
        QSignalSpy changed(&viewport, &ViewportPanel::selectionChanged);
        p->setShowAllLayers(true);
        viewport.setSelectedIndexes({0, 1}); QCOMPARE(viewport.getSelectedIndexes().size(), 2);
        ObjectPropertiesPanel properties; properties.resize(360, 540); properties.show();
        properties.showSelectedObjects({0, 1});
        auto *table = properties.findChild<QTableWidget *>("PropertiesTable"); QVERIFY(table);
        auto *combo = properties.findChild<QComboBox *>("ObjectLayerCombo"); QVERIFY(combo);
        QCOMPARE(combo->count(), 2); QCOMPARE(combo->currentIndex(), -1);
        auto rowFor = [table](const QString &name) { for (int r = 0; r < table->rowCount(); ++r) if (table->item(r, 0)->text() == name) return r; return -1; };
        QVERIFY(rowFor("Ширина") >= 0); QVERIFY(rowFor("Заливка") >= 0);
        QVERIFY(p->setObjectProperty(first.data(), "Ширина", "75"));
        properties.showSelectedObjects({0, 1});
        QCOMPARE(table->item(rowFor("Ширина"), 1)->text(), QString("Разные значения"));
        table->item(rowFor("Ширина"), 1)->setText("90");
        QCOMPARE(dynamic_cast<RectangleObject *>(first.data())->width, 90.);
        QCOMPARE(dynamic_cast<RectangleObject *>(second.data())->width, 90.);
        QCOMPARE(first->getBoundingRect().width(), 94.); QCOMPARE(second->getBoundingRect().width(), 94.);
        QVERIFY(p->undo());
        QCOMPARE(dynamic_cast<RectangleObject *>(p->getObjectAt(0).data())->width, 120.);
        QCOMPARE(dynamic_cast<RectangleObject *>(p->getObjectAt(1).data())->width, 75.);
        first = p->getObjectAt(1); second = p->getObjectAt(0);
        QVERIFY(!p->setObjectsProperty({first, second}, "Ширина", "ошибка"));
        QCOMPARE(first->getBoundingRect().width(), 79.); QCOMPARE(second->getBoundingRect().width(), 124.);
        QVERIFY(p->setObjectsProperty({first, second}, "Заливка", "#ff5c7a"));
        QCOMPARE(dynamic_cast<RectangleObject *>(first.data())->fillColor.name(), QString("#ff5c7a"));
        properties.showSelectedObjects({0, 1});
        combo = properties.findChild<QComboBox *>("ObjectLayerCombo");
        combo->setCurrentIndex(combo->findData(layer)); combo->activated(combo->currentIndex());
        QCOMPARE(first->editorLayerId(), layer); QCOMPARE(second->editorLayerId(), layer);
        p->setShowAllLayers(false); p->setActiveLayer(1);
        QVERIFY(viewport.getSelectedIndexes().isEmpty()); QVERIFY(!changed.isEmpty());
        // Different object types expose the intersection of their property names.
        p->addObject("dashline"); properties.showSelectedObjects({0, 1});
        QVERIFY(rowFor("Слой") >= 0); QVERIFY(rowFor("Заливка") < 0);
        // One restricted object rejects the entire batch without changing the first.
        p->createNewProject("Atomic", 1920, 1080, Qt::black);
        p->addObject("rectangle"); p->addObject("layer3d");
        auto rectangle = p->getObjectAt(1); const auto bounds = rectangle->getBoundingRect();
        QVERIFY(!p->setObjectsProperty({rectangle, p->getObjectAt(0)}, "X", "25"));
        QCOMPARE(rectangle->getBoundingRect(), bounds);
    }
    void layerRenderingAndBatchTransparency() {
        auto *p = ProjectManager::instance();
        p->createNewProject("Layer colors", 640, 480, Qt::black);
        p->addObject("rectangle"); auto first = p->getObjectAt(0);
        const int layer = p->addEditorLayer();
        p->addObject("rectangle"); auto second = p->getObjectAt(0);
        auto *a = dynamic_cast<RectangleObject *>(first.data());
        auto *b = dynamic_cast<RectangleObject *>(second.data()); QVERIFY(a && b);
        a->x = 60.5; a->y = 60.5; a->width = 80; a->height = 60; a->strokeWidth = 0; a->fillColor = Qt::white;
        b->x = 260.5; b->y = 60.5; b->width = 80; b->height = 60; b->strokeWidth = 0; b->fillColor = Qt::white;
        ViewportPanel viewport; viewport.resize(640, 480); viewport.show(); QTest::qWait(5);
        // A hidden layer neither draws nor receives clicks.
        QTest::mouseClick(&viewport, Qt::LeftButton, Qt::NoModifier, QPoint(110, 95));
        QVERIFY(viewport.getSelectedIndexes().isEmpty());
        auto image = viewport.grab().toImage(); QCOMPARE(image.pixelColor(110, 95), QColor(Qt::black));
        p->setShowAllLayers(true); viewport.setSelectedIndexes({0, 1});
        image = viewport.grab().toImage();
        auto colorPixels = [&image](const QRect &region, const QColor &target) {
            int count = 0;
            for (int y = region.top(); y <= region.bottom(); ++y) for (int x = region.left(); x <= region.right(); ++x) {
                const QColor c = image.pixelColor(x, y);
                if (qAbs(c.red() - target.red()) < 25 && qAbs(c.green() - target.green()) < 25 && qAbs(c.blue() - target.blue()) < 25) ++count;
            }
            return count;
        };
        QVERIFY(colorPixels(QRect(70, 66, 85, 65), p->editorLayerColor(1)) > 20);
        QVERIFY(colorPixels(QRect(260, 66, 85, 65), p->editorLayerColor(layer)) > 20);
        image.save(QCoreApplication::applicationDirPath() + "/layer-selection-colors.png");
        QVERIFY(p->setObjectProperty(first.data(), "Прозрачность", "50"));
        ObjectPropertiesPanel properties; properties.showSelectedObjects({0, 1});
        auto *spin = properties.findChild<QSpinBox *>("TransparencySpin");
        auto *slider = properties.findChild<QSlider *>("TransparencySlider"); QVERIFY(spin && slider);
        QCOMPARE(spin->value(), -1); QCOMPARE(spin->text(), QString("Разные"));
        slider->sliderPressed(); slider->setValue(0); slider->sliderReleased();
        QCOMPARE(a->alpha, 255); QCOMPARE(b->alpha, 255); QCOMPARE(spin->minimum(), 0);
        QCOMPARE(spin->text(), QString("0 %")); QVERIFY(spin->specialValueText().isEmpty());
        properties.showObjectProperties(0);
        QCOMPARE(properties.findChild<QSpinBox *>("TransparencySpin")->text(), QString("0 %"));
        QVERIFY(p->undo());
        QCOMPARE(dynamic_cast<RectangleObject *>(p->getObjectAt(1).data())->alpha, 128);
        QCOMPARE(dynamic_cast<RectangleObject *>(p->getObjectAt(0).data())->alpha, 255);
        const auto before = p->getObjectAt(1)->getBoundingRect();
        QVERIFY(!p->setObjectsProperty(p->getObjects(), "Ширина", "nan"));
        QVERIFY(!p->setObjectsProperty(p->getObjects(), "Ширина", "-10"));
        QCOMPARE(p->getObjectAt(1)->getBoundingRect(), before);
    }
    void comboPopupGeometry_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("dialog");
        QTest::newRow("workspace") << QString("WorkspaceLayerCombo") << false;
        QTest::newRow("object-layer") << QString("ObjectLayerCombo") << false;
        QTest::newRow("object-sort") << QString("ObjectListSortCombo") << false;
        QTest::newRow("property") << QString("PropertyValueCombo") << false;
        QTest::newRow("dialog") << QString("DialogCombo") << true;
    }
    void comboPopupGeometry() {
        QFETCH(QString, name);
        QFETCH(bool, dialog);
        std::unique_ptr<QWidget> host(dialog ? static_cast<QWidget *>(new QDialog) : new QWidget);
        host->resize(360, 320);
        auto *combo = new QComboBox(host.get());
        combo->setObjectName(name); combo->setGeometry(20, 20, 240, 36);
        for (int i = 0; i < 6; ++i) combo->addItem(QString("Пункт %1").arg(i + 1));
        host->show(); QTest::qWait(5);
        combo->showPopup(); QTest::qWait(5);
        auto *view = combo->view(); QVERIFY(view->isVisible());
        for (int row = 0; row < combo->count(); ++row) {
            const QRect rect = view->visualRect(combo->model()->index(row, 0));
            QVERIFY2(rect.height() >= combo->fontMetrics().height(), qPrintable(QString("row=%1; height=%2").arg(row).arg(rect.height())));
            QVERIFY2(view->viewport()->rect().contains(rect), qPrintable(QString("%1 row %2: view=%3x%4; item=%5,%6 %7x%8; popup=%9x%10; style=%11")
                .arg(name).arg(row).arg(view->viewport()->width()).arg(view->viewport()->height())
                .arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height())
                .arg(view->window()->width()).arg(view->window()->height()).arg(qApp->style()->objectName())));
        }
        const auto selected = view->visualRect(combo->model()->index(0, 0));
        const auto preview = view->viewport()->grab().toImage();
        const QPoint sample(selected.right() - 6, selected.center().y());
        const qreal ratio = preview.devicePixelRatio();
        QCOMPARE(preview.pixelColor(qRound(sample.x() * ratio), qRound(sample.y() * ratio)), QColor("#00c8f0"));
        view->window()->grab().save(QCoreApplication::applicationDirPath() + "/popup-" + name + ".png");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, view->visualRect(combo->model()->index(5, 0)).center());
        QCOMPARE(combo->currentIndex(), 5);
        for (int i = 6; i < 30; ++i) combo->addItem(QString("Пункт %1").arg(i + 1));
        combo->showPopup(); QTest::qWait(5);
        QVERIFY(view->isVisible()); QVERIFY(view->verticalScrollBar()->maximum() > 0);
        view->scrollTo(combo->model()->index(29, 0)); QTest::qWait(5);
        const QRect last = view->visualRect(combo->model()->index(29, 0));
        QVERIFY(view->viewport()->rect().contains(last));
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, last.center());
        QCOMPARE(combo->currentIndex(), 29);
    }
    void layersWindowWidthMigration() {
        auto settings = ApplicationSettings::create();
        {
            MainWindow window; QTest::qWait(5);
            auto *dock = window.findChild<QDockWidget *>("LayersDock"); QVERIFY(dock);
            dock->setFloating(true); dock->show(); dock->resize(440, 350); QTest::qWait(5);
            settings.setValue("windowGeometry", window.saveGeometry());
            settings.setValue("windowState", window.saveState());
            settings.setValue("layersPanelLayoutVersion", 1);
        }
        {
            MainWindow window; QTest::qWait(5);
            auto *dock = window.findChild<QDockWidget *>("LayersDock"); QVERIFY(dock);
            QCOMPARE(dock->width(), 480);
            QCOMPARE(settings.value("layersPanelLayoutVersion").toInt(), 2);
            dock->show(); dock->resize(560, 350); QTest::qWait(5);
            settings.setValue("windowGeometry", window.saveGeometry());
            settings.setValue("windowState", window.saveState());
        }
        {
            MainWindow window; QTest::qWait(5);
            auto *dock = window.findChild<QDockWidget *>("LayersDock"); QVERIFY(dock);
            QCOMPARE(dock->width(), 560);
            dock->resize(640, 350); QTest::qWait(5);
            settings.setValue("windowGeometry", window.saveGeometry()); settings.setValue("windowState", window.saveState());
            settings.setValue("layersPanelLayoutVersion", 1);
        }
        {
            MainWindow window; QTest::qWait(5);
            auto *dock = window.findChild<QDockWidget *>("LayersDock"); QVERIFY(dock);
            QCOMPARE(dock->width(), 640);
        }
        settings.remove("windowGeometry"); settings.remove("windowState");
    }
    void layersInterfaceLayout() {
        auto *p = ProjectManager::instance();
        p->createNewProject("Layers UI", 640, 480, Qt::black);
        p->addObject("rectangle"); p->addEditorLayer(); p->addObject("dashline");
        LayersPanel layers; layers.resize(480, 350); layers.show(); QTest::qWait(5);
        auto *list = layers.findChild<QScrollArea *>("LayersScrollArea"); QVERIFY(list);
        QCOMPARE(list->widget()->findChildren<QWidget *>("LayerRow", Qt::FindDirectChildrenOnly).size(), 2);
        for (auto *row : list->widget()->findChildren<QWidget *>("LayerRow", Qt::FindDirectChildrenOnly)) {
            auto *name = row->findChild<QLineEdit *>("LayerNameEdit"); QVERIFY(name);
            for (auto *button : row->findChildren<QToolButton *>()) {
                QVERIFY(row->rect().contains(button->geometry()));
                QVERIFY(qAbs(button->geometry().center().y() - name->geometry().center().y()) <= 1);
                QVERIFY(!button->geometry().intersects(name->geometry()));
            }
        }
        auto *all = layers.findChild<QToolButton *>("ShowAllLayersButton"); QVERIFY(all);
        all->click(); QVERIFY(p->showAllLayers());
        auto edits = layers.findChildren<QLineEdit *>("LayerNameEdit"); QCOMPARE(edits.size(), 2);
        QTest::mouseClick(edits[0], Qt::LeftButton); QTest::qWait(1); QCOMPARE(p->activeLayerId(), 1);
        QTest::mouseDClick(edits[0], Qt::LeftButton); QVERIFY(!edits[0]->isReadOnly());
        edits[0]->setText("Основной"); edits[0]->editingFinished(); QTest::qWait(5);
        QCOMPARE(p->editorLayerName(1), QString("Основной"));
        for (auto *button : layers.findChildren<QToolButton *>()) {
            QVERIFY2(layers.rect().contains(QRect(button->mapTo(&layers, QPoint()), button->size())), qPrintable(button->objectName()));
            if (button != all) {
                QCOMPARE(button->width(), button->height());
                QVERIFY(button->text().isEmpty());
                QVERIFY(!button->icon().isNull());
                QVERIFY(!button->icon().pixmap(button->iconSize()).isNull());
            }
        }
        auto *add = layers.findChild<QToolButton *>("AddLayerButton"); QVERIFY(add);
        QVERIFY(add->text().isEmpty()); QVERIFY(!add->icon().isNull());
        layers.grab().save(QCoreApplication::applicationDirPath() + "/layers-panel.png");
        layers.resize(440, 350); QTest::qWait(5);
        for (auto *button : list->findChildren<QToolButton *>())
            QVERIFY2(list->viewport()->rect().contains(QRect(button->mapTo(list->viewport(), QPoint()), button->size())),
                qPrintable(QString("%1; view=%2x%3; button x=%4; row min=%5; row sizehint=%6")
                .arg(button->objectName()).arg(list->viewport()->width()).arg(list->viewport()->height())
                .arg(button->mapTo(list->viewport(), QPoint()).x()).arg(button->parentWidget()->minimumWidth()).arg(button->parentWidget()->minimumSizeHint().width())));
        EditorWorkspacePanel workspace; workspace.resize(800, 500); workspace.show(); QTest::qWait(5);
        auto *combo = workspace.findChild<QComboBox *>("WorkspaceLayerCombo"); QVERIFY(combo);
        QCOMPARE(combo->count(), 2); QVERIFY(!combo->isEditable());
        QCOMPARE(combo->width(), 180);
        QCOMPARE(combo->parentWidget(), workspace.viewport());
        QCOMPARE(combo->pos(), QPoint(8, 8));
        QCOMPARE(workspace.viewport()->geometry().top(), workspace.selectionToolStrip()->geometry().top());
        QCOMPARE(workspace.viewport()->geometry().top(), workspace.layout()->contentsMargins().top());
        QVERIFY(!workspace.findChild<QLabel *>("WorkspaceLayerLabel"));
        workspace.resize(1200, 500); QTest::qWait(5); QCOMPARE(combo->width(), 180);
        combo->setCurrentIndex(1); combo->activated(1); QCOMPARE(p->activeLayerId(), combo->currentData().toInt());
        QVERIFY(workspace.viewport()->rect().contains(combo->geometry()));
        QCOMPARE(workspace.selectionToolStrip()->height(), workspace.viewport()->height());
        ObjectPropertiesPanel properties; properties.resize(360, 520); properties.showSelectedObjects({0, 1}); properties.show(); QTest::qWait(5);
        properties.grab().save(QCoreApplication::applicationDirPath() + "/multi-properties.png");
        // The persistent layer field and ordinary dropdown editors share the same geometry.
        p->addObject("text"); properties.showObjectProperties(0); QTest::qWait(5);
        auto *table = properties.findChild<QTableWidget *>("PropertiesTable"); QVERIFY(table);
        auto *layerCombo = properties.findChild<QComboBox *>("ObjectLayerCombo"); QVERIFY(layerCombo);
        const QRect layerRect(layerCombo->mapTo(table->viewport(), QPoint()), layerCombo->size());
        const int layerRow = table->rowCount() - 1;
        QCOMPARE(table->item(layerRow, 0)->text(), QString("Слой"));
        QVERIFY(table->visualItemRect(table->item(layerRow, 1)).contains(layerRect));
        QVERIFY(!table->visualItemRect(table->item(layerRow - 1, 1)).intersects(layerRect));
        int fontRow = -1;
        for (int row = 0; row < table->rowCount(); ++row)
            if (table->item(row, 0)->text() == "Шрифт") fontRow = row;
        QVERIFY(fontRow >= 0);
        table->editItem(table->item(fontRow, 1)); QTest::qWait(5);
        auto *fontCombo = table->findChild<QComboBox *>("PropertyValueCombo"); QVERIFY(fontCombo);
        QCOMPARE(fontCombo->size(), layerCombo->size());
        const QRect fontRect(fontCombo->mapTo(table->viewport(), QPoint()), fontCombo->size());
        QVERIFY(table->visualItemRect(table->item(fontRow, 1)).contains(fontRect));
        properties.grab().save(QCoreApplication::applicationDirPath() + "/property-dropdowns.png");
        MainWindow window; QTest::qWait(5); window.showNormal(); window.resize(1400, 900); window.show();
        auto *dock = window.findChild<QDockWidget *>("LayersDock"); QVERIFY(dock);
        dock->setFloating(false); window.addDockWidget(Qt::LeftDockWidgetArea, dock); dock->show();
        QTest::qWait(10);
        p->createNewProject("Интерфейс со слоями", 640, 480, Qt::black);
        p->addObject("rectangle"); p->setObjectProperty(p->getObjectAt(0).data(), "X", "80");
        p->renameEditorLayer(1, "Основной");
        const int foreground = p->addEditorLayer(); p->renameEditorLayer(foreground, "Индикация");
        p->addObject("rectangle"); p->setObjectProperty(p->getObjectAt(0).data(), "X", "280");
        p->setShowAllLayers(true);
        auto *viewport = window.findChild<ViewportPanel *>(); QVERIFY(viewport);
        viewport->setSelectedIndexes({0, 1}); viewport->selectionChanged({0, 1});
        QTest::qWait(5);
        auto *layerScroll = dock->findChild<QScrollArea *>("LayersScrollArea"); QVERIFY(layerScroll);
        QTRY_COMPARE(layerScroll->widget()->findChildren<QWidget *>("LayerRow", Qt::FindDirectChildrenOnly).size(), 2);
        for (auto *row : layerScroll->widget()->findChildren<QWidget *>("LayerRow", Qt::FindDirectChildrenOnly)) {
            QVERIFY2(row->isVisible(), qPrintable(QString("hidden %1").arg(row->property("layerId").toInt())));
            QVERIFY(layerScroll->viewport()->rect().contains(QRect(row->mapTo(layerScroll->viewport(), QPoint()), row->size())));
        }
        for (auto *button : dock->findChildren<QToolButton *>())
            QVERIFY2(dock->rect().contains(QRect(button->mapTo(dock, QPoint()), button->size())), qPrintable(button->objectName()));
        window.grab().save(QCoreApplication::applicationDirPath() + "/layers-workspace.png");
    }
    void pythonVectors() {
        QFile file(QString::fromUtf8(PROTOCOL_VECTOR_FILE));
        QVERIFY2(file.open(QIODevice::ReadOnly), "Run packet_reference first to generate the Python vectors.");
        const auto vectors = QJsonDocument::fromJson(file.readAll()).array();
        QVERIFY(vectors.size() >= 1000);
        for (const auto &value : vectors) {
            const auto v = value.toObject();
            const quint32 course = Layer3dFormat::courseToRaw(v["course"].toDouble());
            const quint32 height = Layer3dFormat::heightToRaw(v["height"].toDouble());
            QCOMPARE(course, quint32(v["course_raw"].toInteger()));
            QCOMPARE(height, quint32(v["height_raw"].toInteger()));
            const auto hex = testInit("layer3d", {{"enable", quint32(v["enable"].toInt())},
                {"side", quint32(v["side"].toInt())}, {"x", quint32(v["x"].toInt())},
                {"y", quint32(v["y"].toInt())}, {"course", course}, {"height", height},
                {"yscreen", quint32(v["yscreen"].toInt())}});
            const auto packet = FpgaPacketCompiler::layer3dPacket(hex);
            QCOMPARE(packet.bytes.mid(7,19).toHex(), v["payload"].toString().toLatin1());
            QCOMPARE(packet.bytes.toHex(), v["packet"].toString().toLatin1());
        }
    }
    void layer3dControlWord() {
        auto *p = ProjectManager::instance(); QTemporaryDir temp;
        QVERIFY(p->createNewProject("3D", 640, 480, Qt::black));
        QCOMPARE(p->addObject("layer3d"), 0);
        auto *view = p->threeDViewObject(); QVERIFY(view && view->isEnabled() && !view->isLeftAnchored());
        QVERIFY(p->setAircraftState(1.015625, 2048.5, -0.25, 90, 1023));
        const auto initial = view->serializeInit();
        QCOMPARE(BitParser::extract(initial, 0, 2), 3u);
        QCOMPARE(BitParser::extract(initial, 2, 19), 65u);
        QCOMPARE(BitParser::extract(initial, 21, 19), 131104u);
        QCOMPARE(BitParser::extract(initial, 40, 19), 131072u);
        QCOMPARE(BitParser::extractSigned(initial, 59, 17), -1);
        QCOMPARE(BitParser::extract(initial, 76, 10), 1023u);
        auto draw = [view] {
            QImage image(640, 480, QImage::Format_ARGB32); image.fill(Qt::transparent);
            QPainter painter(&image); view->draw(painter); painter.end(); return image;
        };
        QCOMPARE(draw().pixelColor(80, 200).alpha(), 0);
        QVERIFY(p->setObjectProperty(view, "Положение", "Слева"));
        QVERIFY(draw().pixelColor(80, 200).alpha() > 0);
        QVERIFY(p->setObjectProperty(view, "Включен", "нет"));
        QCOMPARE(draw().pixelColor(80, 200).alpha(), 0);
        QVERIFY(view->isExportEnabled() && view->isViewVisible());
        QString expected = initial; BitParser::inject(expected, 0, 2, 0);
        QCOMPARE(view->serializeInit(), expected);
        QString error; const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(bundle.document.isValid(), qPrintable(error));
        QCOMPARE(bundle.packets.size(), 1);
        QCOMPARE(bundle.packets.first().type, FpgaPacketType::Layer3d);
        QCOMPARE(bundle.packets.first().payloadSize, 19);
        QCOMPARE(bundle.packets.first().bytes.size(), 30);
        QCOMPARE(bundle.packets.first().bytes[7], char(4)); // x = 65, оба флага сброшены
        QVERIFY(FpgaUartTransport::sceneBytes(bundle).isEmpty());
        QVERIFY(p->undo()); QVERIFY(p->threeDViewObject()->isEnabled());
        QVERIFY(p->redo()); QCOMPARE(p->threeDViewObject()->serializeInit(), expected);
        for (const bool exported : {true, false}) {
            QVERIFY(p->setObjectExportEnabled(0, exported));
            const auto path = temp.filePath("view.xml");
            QVERIFY2(p->saveToFile(path), qPrintable(p->lastErrorMessage()));
            QVERIFY2(p->loadFromFile(path), qPrintable(p->lastErrorMessage()));
            QCOMPARE(p->threeDViewObject()->serializeInit(), expected);
            QCOMPARE(p->threeDViewObject()->isExportEnabled(), exported);
        }
    }
    void layer3dLegacyProjects() {
        auto *p = ProjectManager::instance(); QTemporaryDir temp;
        const auto path = temp.filePath("legacy.xml");
        for (const bool exported : {true, false}) for (const bool left : {true, false}) {
            QVERIFY(p->createNewProject("Legacy", 640, 480, Qt::black));
            QCOMPARE(p->addObject("layer3d"), 0);
            QVERIFY(p->setObjectExportEnabled(0, exported));
            QVERIFY(p->saveToFile(path));
            QDomDocument xml; QString error;
            QVERIFY(ProjectXmlFile::read(path, &xml, &error));
            if (xml.firstChild().isProcessingInstruction()) xml.removeChild(xml.firstChild());
            auto root = xml.documentElement();
            auto meta = root.firstChildElement("editor").firstChildElement("scene").firstChildElement("object");
            if (exported) {
                auto schema = root.firstChildElement("parameters").firstChildElement("layer3d");
                schema.removeChild(schema.firstChildElement("enable"));
                schema.removeChild(schema.firstChildElement("side"));
                for (auto f = schema.firstChildElement(); !f.isNull(); f = f.nextSiblingElement())
                    f.setAttribute("offset", f.attribute("offset").toInt() - 2);
            } else meta = meta.firstChildElement("parameters");
            meta.setAttribute("left-anchored", left ? "true" : "false");
            QString old(38, '0');
            BitParser::inject(old, 0, 19, 65); BitParser::inject(old, 19, 19, 131104);
            BitParser::inject(old, 38, 19, 400001); BitParser::inject(old, 57, 17, 0x1ffff);
            BitParser::inject(old, 74, 10, 989); BitParser::inject(old, 84, 32, 0xffffffff);
            BitParser::inject(old, 148, 2, 3);
            auto init = xml.elementsByTagName("init").at(0).toElement();
            init.firstChild().setNodeValue(old);
            QVERIFY(ProjectXmlFile::write(path, xml, &error));
            for (int pass = 0; pass < 2; ++pass) {
                QVERIFY2(p->loadFromFile(path), qPrintable(p->lastErrorMessage()));
                const auto *view = p->threeDViewObject(); QVERIFY(view && view->isEnabled());
                QCOMPARE(view->isLeftAnchored(), left); QCOMPARE(view->isExportEnabled(), exported);
                QCOMPARE(view->aircraftX(), 1.015625); QCOMPARE(view->aircraftY(), 2048.5);
                QCOMPARE(view->aircraftAltitude(), -0.25); QCOMPARE(view->aircraftScreenY(), 989);
                QCOMPARE(BitParser::extract(view->serializeInit(), 40, 19), 400001u);
                QVERIFY(Layer3dFormat::isValidInit(view->serializeInit()));
                QVERIFY(p->saveToFile(path));
            }
        }
    }
    void modelAndHistory() {
        auto *p = ProjectManager::instance();
        QVERIFY(p->createNewProject("3D test",1920,1080,Qt::black));
        QVERIFY(p->addObject("layer3d") >= 0);
        auto *view = p->threeDViewObject();
        QCOMPARE(view->aircraftScreenY(),1023);
        const auto revision=p->sceneRevision();
        QVERIFY(p->setAircraftState(1.015625,2048.5,8000.25,45.05,123));
        QCOMPARE(p->sceneRevision(),revision);
        QCOMPARE(view->aircraftX(),1.015625);
        QCOMPARE(view->aircraftY(),2048.5);
        QCOMPARE(view->aircraftAltitude(),8000.25);
        QCOMPARE(view->aircraftScreenY(),123);
        const QString expected=view->serializeInit();
        QVERIFY(p->undo()); QCOMPARE(p->threeDViewObject()->aircraftScreenY(),1023);
        QVERIFY(p->redo()); QCOMPARE(p->threeDViewObject()->serializeInit(),expected);
        QTemporaryDir temp;
        QVERIFY2(p->saveToFile(temp.filePath("scene.xml")), qPrintable(p->lastErrorMessage()));
        QVERIFY(p->loadFromFile(temp.filePath("scene.xml")));
        QCOMPARE(p->threeDViewObject()->serializeInit(),expected);
        p->setAircraftState(-1,99999,-99999,360,99999);
        QCOMPARE(p->threeDViewObject()->aircraftX(),0.);
        QCOMPARE(p->threeDViewObject()->aircraftY(),8191.);
        QCOMPARE(p->threeDViewObject()->aircraftAltitude(),-16384.);
        QCOMPARE(p->threeDViewObject()->aircraftScreenY(),1023);
        auto *restored=p->threeDViewObject();
        QString reserved=restored->serializeInit();
        BitParser::inject(reserved,86,32,0x89ABCDEF);
        BitParser::inject(reserved,118,32,0xFEDCBA98);
        BitParser::inject(reserved,150,2,3);
        QVERIFY(FpgaPacketCompiler::layer3dPacket(reserved).bytes.isEmpty());
        const auto clean = restored->serializeInit();
        restored->parse(reserved,FpgaSchemaRegistry::instance()->buildSchema("layer3d"));
        QCOMPARE(restored->serializeInit(), clean);
        QVERIFY(p->setAircraftState(1234.25,5678.5,16000.75,359.95,1022));
        const QString normalized = restored->serializeInit();
        QVERIFY(Layer3dFormat::isValidInit(normalized));
        QVERIFY(p->saveToFile(temp.filePath("reserved.xml")));
        QVERIFY(p->loadFromFile(temp.filePath("reserved.xml")));
        QCOMPARE(p->threeDViewObject()->serializeInit(), normalized);
    }
    void strictXmlAndEditorFlags() {
        auto *p = ProjectManager::instance();
        QVERIFY(p->createNewProject("Strict XML", 640, 480, Qt::black));
        for (const auto &type : {"aviahorizont", "dashline", "rectangle", "rectangle_a", "RibonScale", "staticgroup", "rotationobject", "layer3d", "text"})
            QVERIFY(p->addObject(type) >= 0);
        const auto baseline = p->buildCompiledFpgaXml();
        QString error;
        QVERIFY2(FpgaSchemaRegistry::instance()->validateXml(baseline, &error), qPrintable(error));
        const auto compiled = FpgaCompiledDocument::fromDomDocument(baseline, &error);
        QVERIFY2(compiled.isValid(), qPrintable(error));
        const int objectCount = p->getObjectCount();
        const int group = p->groupObjects({0, 1, 1, 2});
        QVERIFY(group >= 0);
        QCOMPARE(p->groupMembers(group).size(), 3);
        QVERIFY(p->setGroupSelectionLocked(group, true));
        QVERIFY(p->setGroupViewVisible(group, false));
        for (int i = 0; i < objectCount; ++i) {
            p->setObjectViewVisible(i, false);
            p->setObjectSelectionLocked(i, true);
        }
        // Группы, видимость и замочки не меняют даже биты init.
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), baseline.toByteArray());
        p->threeDViewObject()->setLeftAnchored(true);
        auto expectedView = compiled.objects.first().iparams.first();
        QCOMPARE(BitParser::extract(expectedView, 0, 2), 3u);
        BitParser::inject(expectedView, 1, 1, 0);
        const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(bundle.document.objects.first().iparams.first(), expectedView);
        QTemporaryDir temp;
        QVERIFY2(p->saveToFile(temp.filePath("scene.xml")), qPrintable(p->lastErrorMessage()));
        QVERIFY2(p->loadFromFile(temp.filePath("scene.xml")), qPrintable(p->lastErrorMessage()));
        QCOMPARE(p->getObjectCount(), objectCount);
        QCOMPARE(p->objectGroups().size(), 1);
        QCOMPARE(p->groupMembers(group), (QList<int>{0, 1, 2}));
        for (const auto &object : p->getObjects()) {
            QVERIFY(!object->isViewVisible());
            QVERIFY(object->isSelectionLocked());
        }
        QVERIFY(p->threeDViewObject()->isLeftAnchored());
        const auto reloaded = FpgaCompiledDocument::fromDomDocument(p->buildCompiledFpgaXml(), &error);
        QCOMPARE(reloaded.objects.size(), compiled.objects.size());
        for (int i = 0; i < compiled.objects.size(); ++i) {
            // Порядок пар кернинга в XML не меняет их смысл.
            QCOMPARE(reloaded.objects[i].type, compiled.objects[i].type);
            QCOMPARE(reloaded.objects[i].iparams, i == 0 ? QStringList{expectedView} : compiled.objects[i].iparams);
            QCOMPARE(reloaded.objects[i].data, compiled.objects[i].data);
        }
        QCOMPARE(reloaded.fonts.keys(), compiled.fonts.keys());
        for (const int index : compiled.fonts.keys()) {
            QCOMPARE(reloaded.fonts[index].maskData, compiled.fonts[index].maskData);
            QCOMPARE(reloaded.fonts[index].kerningPairs, compiled.fonts[index].kerningPairs);
        }
        const QList<QPair<QString, QString>> oldNames = {
            {"aviahorizont", "aviagorizont"}, {"aviahorizont", "aviaGorizont"},
            {"dashline", "dashed_line"}, {"dashline", "DASHED_line"},
            {"rotationobject", "rotation_object"}, {"staticgroup", "static_group"},
            {"RibonScale", "ribonscale"}, {"layer3d", "three_d_view"}
        };
        for (const auto &names : oldNames) {
            auto xml = baseline.toString();
            xml.replace(names.first, names.second);
            QDomDocument invalid; QVERIFY(invalid.setContent(xml));
            QVERIFY(!FpgaSchemaRegistry::instance()->validateXml(invalid, &error));
            QVERIFY(!error.isEmpty());
            QVERIFY(!FpgaCompiledDocument::fromDomDocument(invalid, &error).isValid());
            QFile file(temp.filePath("invalid.xml")); QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(xml.toUtf8()); file.close();
            QVERIFY(!p->loadFromFile(file.fileName()));
            QCOMPARE(p->getObjectCount(), objectCount); // Не стираем открытый проект при отказе.
            QVERIFY(p->addObject(names.second) < 0);
        }
        auto oldSchema = baseline.toString(); oldSchema.replace("yscreen", "pitch");
        QDomDocument invalid; QVERIFY(invalid.setContent(oldSchema));
        QVERIFY(!FpgaSchemaRegistry::instance()->validateXml(invalid, &error));
    }
    void staticImageRegionsAndLayerOrder() {
        auto *p = ProjectManager::instance();
        p->createNewProject("Static regions", 80, 80, QColor("#345678"));
        QTemporaryDir temp;
        QFile file(temp.filePath("circles.svg")); QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("<svg xmlns='http://www.w3.org/2000/svg' width='48' height='48'>"
                   "<circle cx='24' cy='24' r='21' fill='#00ff00' stroke='black' stroke-width='4'/>"
                   "<circle cx='24' cy='24' r='4' fill='black'/></svg>"); file.close();
        QVERIFY(p->importImage(file.fileName()) >= 0);
        auto object = p->getObjectAt(0);
        auto *image = dynamic_cast<ImageObject *>(object.data()); QVERIFY(image);
        image->x = 0; image->y = 0; image->width = 48; image->height = 48;
        const auto original = image->maskComponents();
        QCOMPARE(original.size(), 3); // Сглаживание не создаёт дополнительных цветовых блоков.
        const int outline = original[0].layerIndex, fill = original[1].layerIndex, center = original[2].layerIndex;
        QCOMPARE(original[0].color, original[2].color);
        QVERIFY(original[1].color.green() > 240);
        QVERIFY(original[2].bounds.width() < original[0].bounds.width());
        bool partialAlpha = false;
        for (const auto &component : original)
            for (int y = 0; y < component.mask.height(); ++y)
                for (int x = 0; x < component.mask.width(); ++x) {
                    const int alpha = component.mask.pixelColor(x, y).alpha();
                    partialAlpha |= alpha > 0 && alpha < 255;
                }
        QVERIFY(partialAlpha);
        auto orderProperty = [](int id) { return QString("Слой %1: Порядок").arg(id + 1); };
        auto colorProperty = [](int id) { return QString("Слой %1: Цвет").arg(id + 1); };
        QString error;
        auto before = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(before.document.isValid(), qPrintable(error));
        FpgaSimulator simulator; simulator.loadBundle(before);
        QCOMPARE(simulator.renderFrame().pixelColor(24, 24), p->getBackgroundColor());
        QVERIFY(p->setObjectsProperty({object}, orderProperty(center), "1"));
        QVERIFY(p->setObjectsProperty({object}, orderProperty(fill), "2"));
        const auto ordered = image->maskComponents();
        QCOMPARE(ordered[0].layerIndex, center); QCOMPARE(ordered[1].layerIndex, fill); QCOMPARE(ordered[2].layerIndex, outline);
        for (const auto &component : ordered) {
            const auto originalComponent = original[component.layerIndex];
            QCOMPARE(component.bounds, originalComponent.bounds); QCOMPARE(component.mask, originalComponent.mask);
        }
        QVERIFY(!image->setObjectProperty(orderProperty(center), "0"));
        QVERIFY(!image->setObjectProperty(orderProperty(center), "4"));
        QVERIFY(p->setObjectsProperty({object}, colorProperty(center), "#ff00ff"));
        const auto colored = image->maskComponents();
        QCOMPARE(colored[0].color, QColor(Qt::magenta)); QCOMPARE(colored[2].color, original[0].color);
        const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(bundle.document.isValid(), qPrintable(error));
        QCOMPARE(bundle.document.objects.first().iparams.size(), 3);
        simulator.loadBundle(bundle);
        const auto frame = simulator.renderFrame();
        QCOMPARE(frame.pixelColor(24, 24), QColor(Qt::magenta));
        QCOMPARE(frame.pixelColor(24, 12), colored[1].color);
        QCOMPARE(frame.pixelColor(24, 2), colored[2].color);
        const auto bytes = FpgaUartTransport::sceneBytes(bundle);
        auto clone = image->clone();
        QCOMPARE(static_cast<ImageObject *>(clone.data())->maskComponents()[0].color, QColor(Qt::magenta));
        QVERIFY(p->undo());
        QCOMPARE(static_cast<ImageObject *>(p->getObjectAt(0).data())->maskComponents()[0].color, original[2].color);
        QVERIFY(p->redo());
        // Отключённый от экспорта объект сохраняет исходный SVG и настройки областей.
        const auto sourceProject = temp.filePath("source.xml");
        QVERIFY(p->setObjectExportEnabled(0, false)); QVERIFY(p->saveToFile(sourceProject));
        QDomDocument invalid; QVERIFY(ProjectXmlFile::read(sourceProject, &invalid, &error));
        auto layers = invalid.elementsByTagName("color-layers").at(0).toElement();
        auto firstLayer = layers.firstChildElement("layer");
        firstLayer.nextSiblingElement("layer").setAttribute("order", firstLayer.attribute("order"));
        const auto invalidProject = temp.filePath("invalid.xml"); QVERIFY(ProjectXmlFile::write(invalidProject, invalid, &error));
        const auto keptObject = p->getObjectAt(0);
        QVERIFY(!p->loadFromFile(invalidProject)); QCOMPARE(p->getObjectAt(0), keptObject);
        QVERIFY2(p->loadFromFile(sourceProject), qPrintable(p->lastErrorMessage()));
        image = static_cast<ImageObject *>(p->getObjectAt(0).data());
        QCOMPARE(image->format, QString("svg"));
        QCOMPARE(image->layerPosition(center), 1); QCOMPARE(image->layerPosition(fill), 2);
        QVERIFY(p->setObjectExportEnabled(0, true));
        QCOMPARE(FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)), bytes);
        // Экспортируемый объект восстанавливается из init/data в том же порядке.
        const auto hardwareProject = temp.filePath("hardware.xml"); QVERIFY(p->saveToFile(hardwareProject));
        QVERIFY2(p->loadFromFile(hardwareProject), qPrintable(p->lastErrorMessage()));
        QCOMPARE(FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)), bytes);
        image = static_cast<ImageObject *>(p->getObjectAt(0).data());
        QVERIFY(p->setObjectsProperty({p->getObjectAt(0)}, "Слой 1: Порядок", "3"));
        QCOMPARE(image->maskComponents().last().color, QColor(Qt::magenta));
    }
    void staticImageRegionIdentityAndLimits() {
        QImage source(16, 8, QImage::Format_ARGB32); source.fill(Qt::transparent);
        { QPainter painter(&source); painter.fillRect(1, 1, 3, 3, Qt::black); painter.fillRect(11, 4, 3, 3, Qt::black); }
        ImageObject image; image.setRasterImage(source, {});
        QCOMPARE(image.maskComponents().size(), 2);
        QVERIFY(image.setObjectProperty("Слой 1: Цвет", "#ff0000"));
        QVERIFY(image.setObjectProperty("Слой 2: Порядок", "1"));
        image.width *= 2; image.height *= 2; image.mirrorHorizontal = true;
        const auto components = image.maskComponents(); QCOMPARE(components.size(), 2);
        QCOMPARE(components[0].layerIndex, 1); QCOMPARE(components[0].color, QColor(Qt::black));
        QCOMPARE(components[1].layerIndex, 0); QCOMPARE(components[1].color, QColor(Qt::red));
        QVERIFY(components[1].bounds.x() > components[0].bounds.x());
        // Старые настройки цвета распространяются на обе отдельные области.
        image.setColorLayers({{Qt::black, Qt::blue, false}});
        QCOMPARE(image.colorLayers().size(), 2);
        for (const auto &component : image.maskComponents()) QCOMPARE(component.color, QColor(Qt::blue));
        // Пиксели диагонали образуют один блок; разнесённые островки — разные.
        QImage diagonal(9, 9, QImage::Format_ARGB32); diagonal.fill(Qt::transparent);
        for (int i = 0; i < 9; ++i) diagonal.setPixelColor(i, i, Qt::white);
        image.setRasterImage(diagonal, {}); QCOMPARE(image.maskComponents().size(), 1);
        QImage islands(18, 1, QImage::Format_ARGB32); islands.fill(Qt::transparent);
        for (int i = 0; i < 18; i += 2) islands.setPixelColor(i, 0, Qt::white);
        image.setRasterImage(islands, {}); QCOMPARE(image.maskComponents().size(), 9);
        QVERIFY(!FpgaResourceLimits::inspect(image).errors.isEmpty());
        ImageObject rotating(ImageObject::Kind::Rotating); rotating.setRasterImage(source, {});
        QCOMPARE(rotating.maskComponents().size(), 1); // Вращающиеся изображения сохраняют прежнее разбиение.
    }
    void staticPartitionPreservesHardwarePixels() {
        auto *p=ProjectManager::instance(); QVERIFY(p->createNewProject("Static partition",320,240,QColor("#102030")));
        QVERIFY(p->addObject("staticgroup")>=0);
        auto source=p->getObjectAt(0);auto *group=static_cast<StaticGroupObject *>(source.data());
        QImage a(16,12,QImage::Format_ARGB32),b(8,6,QImage::Format_ARGB32);b.fill(Qt::yellow);
        for(int y=0;y<12;++y)for(int x=0;x<16;++x){QColor color("#33aacc");color.setAlpha(qRound(((x+y)%8)*255.0/7));a.setPixelColor(x,y,color);}
        group->states={{50,60,16,12,0,QColor("#33aacc"),true},{54,63,8,6,192,Qt::yellow,true}};group->maskImages={a,b};group->groupNumber=2;
        QString error;const auto original=FpgaProjectPacketBuilder::buildCurrentProject(&error);QVERIFY2(error.isEmpty(),qPrintable(error));
        FpgaSimulator before;before.loadBundle(original);const auto frame=before.renderFrame();
        auto document=StaticImageDocument::fromObject(*source,&error);QVERIFY2(document.validate(&error),qPrintable(error));
        const auto preview=document.render();QCOMPARE(document.originalCells,qint64(240));
        QVERIFY(document.split(0,Qt::Vertical,8));
        QVERIFY(document.split(document.regionAt(QPointF(2,8)),Qt::Horizontal,6));
        QVERIFY(document.split(document.regionAt(QPointF(12,8)),Qt::Horizontal,6));
        QCOMPARE(document.regions.size(),4);QCOMPARE(document.cells(),qint64(240));QCOMPARE(document.render(),preview);
        QVERIFY2(p->applyStaticImageDocument(0,document,&error),qPrintable(error));
        const auto optimized=qSharedPointerDynamicCast<OptimizedStaticImageObject>(p->getObjectAt(0));QVERIFY(optimized);
        QVERIFY(!optimized->canResize());QCOMPARE(optimized->x,50.);QCOMPARE(optimized->y,60.);
        const auto bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error);QVERIFY2(error.isEmpty(),qPrintable(error));
        QCOMPARE(bundle.document.memories.size(),4);QCOMPARE(bundle.document.objects.size(),4);
        FpgaSimulator after;after.loadBundle(bundle);QCOMPARE(after.renderFrame(),frame);
        auto invalid=document;QVERIFY(!invalid.mergeRegions({0,1,2})); // Г-образная область не является прямоугольником.
        QVERIFY(document.mergeRegions({0,1,2,3}));QCOMPARE(document.regions.size(),1);QCOMPARE(document.render(),preview);
        QVERIFY(p->undo());QVERIFY(p->getObjectAt(0)->canResize());QVERIFY(!p->getObjectAt(0)->isStaticImageEditing());
        QVERIFY(p->redo());QVERIFY(p->getObjectAt(0)->isStaticImageOptimized());
        QCOMPARE(p->createSymmetry({0},Qt::Vertical),QList<int>{1});
        auto copy=qSharedPointerDynamicCast<SymmetryCopyObject>(p->getObjectAt(1));QVERIFY(copy);
        QVERIFY2(p->applyStaticImageDocument(0,document,&error),qPrintable(error));QCOMPARE(copy->source(),p->getObjectAt(0));
        QTemporaryDir temp;QVERIFY2(p->saveToFile(temp.filePath("optimized-copy.xml")),qPrintable(p->lastErrorMessage()));
        QVERIFY2(p->loadFromFile(temp.filePath("optimized-copy.xml")),qPrintable(p->lastErrorMessage()));
        copy=qSharedPointerDynamicCast<SymmetryCopyObject>(p->getObjectAt(1));QVERIFY(copy);QCOMPARE(copy->source(),p->getObjectAt(0));
    }
    void staticOptimizationXmlAndMemory() {
        auto *p=ProjectManager::instance();QTemporaryDir temp;QString error;
        QVERIFY(p->createNewProject("Optimized XML",320,240,QColor("#243447")));
        QVERIFY(p->addObject("layer3d")>=0);QVERIFY(p->addObject("rectangle")>=0);QVERIFY(p->addObject("staticgroup")>=0);
        auto *group=static_cast<StaticGroupObject *>(p->getObjectAt(0).data());
        QImage mask(32,32,QImage::Format_ARGB32);mask.fill(Qt::transparent);
        {QPainter painter(&mask);painter.fillRect(2,2,4,4,Qt::white);painter.fillRect(26,26,4,4,Qt::white);}
        group->states={{20,30,32,32,0,Qt::white,true}};group->maskImages={mask};
        FpgaSimulator before;before.loadBundle(FpgaProjectPacketBuilder::buildCurrentProject(&error));QVERIFY(error.isEmpty());
        auto document=StaticImageDocument::fromObject(*group,&error);
        QVERIFY(document.split(0,Qt::Vertical,8));QVERIFY(document.split(document.regionAt(QPointF(16,16)),Qt::Vertical,24));
        for(double x:{4.,16.,28.}){QVERIFY(document.split(document.regionAt(QPointF(x,16)),Qt::Horizontal,8));QVERIFY(document.split(document.regionAt(QPointF(x,16)),Qt::Horizontal,24));}
        QCOMPARE(document.regions.size(),9);document.excludeEmpty();QCOMPARE(document.exportedRegions().size(),2);QCOMPARE(document.cells(),qint64(128));
        QVERIFY2(p->applyStaticImageDocument(0,document,&error),qPrintable(error));
        const auto bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error);QVERIFY2(error.isEmpty(),qPrintable(error));
        QCOMPARE(bundle.document.memories.size(),2);QCOMPARE(bundle.document.memories[0].data.size()+bundle.document.memories[1].data.size(),128);
        FpgaSimulator after;after.loadBundle(bundle);QCOMPARE(after.renderFrame(),before.renderFrame());
        const QString path=temp.filePath("optimized.xml");QVERIFY2(p->saveToFile(path),qPrintable(p->lastErrorMessage()));
        QDomDocument saved;QVERIFY(ProjectXmlFile::read(path,&saved,&error));
        const auto hardware=saved.documentElement().firstChildElement("objects");QCOMPARE(hardware.elementsByTagName("staticgroup").size(),2);
        auto object=saved.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object");
        QCOMPARE(object.attribute("type"),QString("optimized-static"));QCOMPARE(object.firstChildElement("hardware-references").elementsByTagName("ref").size(),2);
        QVERIFY2(p->loadFromFile(path),qPrintable(p->lastErrorMessage()));
        auto restored=qSharedPointerDynamicCast<OptimizedStaticImageObject>(p->getObjectAt(0));QVERIFY(restored);
        QCOMPARE(restored->document.regions.size(),9);QCOMPARE(restored->document.originalCells,qint64(1024));QVERIFY(!restored->canResize());
        QCOMPARE(restored->document.render(),document.render());
        QVERIFY(!p->setObjectProperty(restored.data(),"Ширина","64"));
        restored->moveBy(1.5,2.5);const auto groups=restored->hardwareGroups();QCOMPARE(groups[0]->states[0].x,22);QCOMPARE(groups[1]->states[0].x,46);
        restored->moveBy(-1.5,-2.5);
        // Ссылки и сохранённые маски проверяются до замены текущей сцены.
        for(int corrupt=0;corrupt<3;++corrupt){
            auto bad=saved.cloneNode(true).toDocument();
            auto meta=bad.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object");
            auto refs=meta.firstChildElement("hardware-references");
            if(corrupt==0)refs.firstChildElement("ref").setAttribute("index",9999);
            if(corrupt==1)refs.lastChildElement("ref").setAttribute("index",refs.firstChildElement("ref").attribute("index"));
            if(corrupt==2){auto data=bad.documentElement().firstChildElement("objects").firstChildElement("staticgroup").firstChildElement("data");data.firstChild().setNodeValue(QString("0"));}
            if(bad.firstChild().isProcessingInstruction())bad.removeChild(bad.firstChild());
            const auto broken=temp.filePath(QString("broken-%1.xml").arg(corrupt));QVERIFY(ProjectXmlFile::write(broken,bad,&error));
            QVERIFY(!p->loadFromFile(broken));QCOMPARE(p->getObjectAt(0).data(),restored.data());
        }
        const auto copy=p->duplicateObjects({0});QCOMPARE(copy.size(),1);QVERIFY(p->getObjectAt(0)->isStaticImageOptimized());
        auto duplicate=qSharedPointerDynamicCast<OptimizedStaticImageObject>(p->getObjectAt(0));duplicate->document.regions[0].masks[0].color=Qt::blue;
        QCOMPARE(restored->document.regions[0].masks[0].color,QColor(Qt::white));
        QVERIFY(p->removeObjects({0}));
        QVERIFY(p->setObjectExportEnabled(0,false));QVERIFY(p->saveToFile(path));QVERIFY(p->loadFromFile(path));
        QVERIFY(p->getObjectAt(0)->isStaticImageOptimized());QVERIFY(!p->getObjectAt(0)->isExportEnabled());
    }
    void staticMaskUnionAndEmptyExport() {
        StaticImageDocument document;document.size=QSize(6,2);document.originalCells=16;
        StaticImageRegion region;region.name="Part";region.rect=QRect(0,0,6,2);
        region.masks={{{0,0,4,2},Qt::black,QByteArray::fromHex("0001070000070000"),true},{{2,0,4,2},Qt::cyan,QByteArray::fromHex("0703020000000407"),true}};
        document.regions={region};QVERIFY(document.validate());QVERIFY(document.mergeMasks(0,{0,1},Qt::cyan));
        QCOMPARE(document.regions[0].masks.size(),1);QCOMPARE(document.regions[0].masks[0].color,QColor(Qt::cyan));
        QCOMPARE(document.regions[0].masks[0].data,QByteArray::fromHex("000107030200000700000407"));
        auto *p=ProjectManager::instance();QVERIFY(p->createNewProject("Empty optimized",80,80,Qt::black));QVERIFY(p->addObject("staticgroup")>=0);
        auto empty=StaticImageDocument::fromObject(*p->getObjectAt(0));empty.regions[0].excluded=true;QString error;
        QVERIFY2(p->applyStaticImageDocument(0,empty,&error),qPrintable(error));
        const auto bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error);QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(bundle.packets.isEmpty());QVERIFY(bundle.document.memories.isEmpty());
        QTemporaryDir temp;QVERIFY(p->saveToFile(temp.filePath("empty.xml")));QVERIFY2(p->loadFromFile(temp.filePath("empty.xml")),qPrintable(p->lastErrorMessage()));
        QVERIFY(p->getObjectAt(0)->isStaticImageOptimized());
    }
    void imageRasterCacheInvalidationAndMovement() {
        ImageObject image;
        QImage source(96, 64, QImage::Format_ARGB32); source.fill(Qt::transparent);
        { QPainter painter(&source); painter.fillRect(2, 4, 30, 28, Qt::red); painter.fillRect(50, 12, 30, 40, Qt::blue); }
        image.setRasterImage(source, "Cache");
        const auto original = image.renderedImage(); const auto revision = image.rasterRevision();
        const auto components = image.maskComponents(); QVERIFY(!components.isEmpty());
        QElapsedTimer timer; timer.start();
        for (int i = 0; i < 500; ++i) {
            image.moveBy(1, 1);
            QCOMPARE(image.renderedImage().cacheKey(), original.cacheKey());
            QCOMPARE(image.maskComponents().first().mask.cacheKey(), components.first().mask.cacheKey());
            QCOMPARE(image.rasterRevision(), revision);
        }
        qInfo("500 cached image moves: %lld us", qint64(timer.nsecsElapsed() / 1000));
        const auto editedColor = QColor("#00c8f0");
        QVERIFY(image.setObjectProperty("Слой 1: Цвет", editedColor.name()));
        const auto recolored = image.renderedImage();
        QVERIFY(image.rasterRevision() > revision); QCOMPARE(recolored.pixelColor(5, 6), editedColor);
        QCOMPARE(original.pixelColor(5, 6), QColor(Qt::red)); // Previously returned images stay immutable.
        const auto colorRevision = image.rasterRevision(); image.width = 192;
        QCOMPARE(image.renderedImage().width(), 192); QVERIFY(image.rasterRevision() > colorRevision);
        image.mirrorHorizontal = true;
        QCOMPARE(image.renderedImage().pixelColor(192 - 10 - 1, 6), editedColor);
        auto replacement = source; replacement.fill(Qt::green);
        image.setRasterImage(replacement, "Replacement"); image.mirrorHorizontal = false;
        QCOMPARE(image.renderedImage().pixelColor(5, 6), QColor(Qt::green));
        image.setSvgData("<svg xmlns='http://www.w3.org/2000/svg' width='10' height='8'><rect width='10' height='8' fill='#ff0000'/></svg>", "SVG", QSize(10, 8));
        QCOMPARE(image.renderedImage().pixelColor(5, 4), QColor(Qt::red));
        image.setSourcePayload("<svg xmlns='http://www.w3.org/2000/svg' width='10' height='8'><rect width='10' height='8' fill='#0000ff'/></svg>");
        QCOMPARE(image.renderedSourceImage().pixelColor(5, 4), QColor(Qt::blue));
        auto clone = qSharedPointerDynamicCast<ImageObject>(image.clone()); QVERIFY(clone);
        QCOMPARE(clone->renderedImage(), image.renderedImage());
    }
    void staticEditorBeforeAfterStatistics() {
        auto *p = ProjectManager::instance(); QVERIFY(p->createNewProject("Statistics snapshots", 100, 100, Qt::black));
        QVERIFY(p->addObject("staticgroup") >= 0);
        auto *group = static_cast<StaticGroupObject *>(p->getObjectAt(0).data());
        QImage image(40, 20, QImage::Format_ARGB32); image.fill(Qt::transparent);
        { QPainter painter(&image); painter.fillRect(0, 0, 20, 20, Qt::white); }
        group->states = {{0, 0, 40, 20, 0, Qt::white, true}}; group->maskImages = {image};
        StaticImageEditorPanel editor; editor.resize(1100, 760); editor.show(); editor.setSelectedObjects({0}); editor.beginEditing();
        auto readStatistics = [&] {
            QMap<QString, QString> values;
            for (auto *label : editor.findChildren<QLabel *>("StaticStatValue"))
                values.insert(label->property("statistic").toString(), label->text());
            return values;
        };
        const auto baseline = readStatistics(); const QLocale locale;
        QCOMPARE(baseline["regions"], locale.toString(1)); QCOMPARE(baseline["after"], locale.toString(800));
        auto *cut = editor.findChild<QFrame *>("StaticCutCard"); QVERIFY(cut);
        QLabel *statsTitle = nullptr;
        for (auto *label : editor.findChildren<QLabel *>()) if (label->text() == "Данные изображения") statsTitle = label;
        QVERIFY(statsTitle); QTest::qWait(5);
        const int gap = statsTitle->mapTo(&editor, QPoint()).y() - cut->mapTo(&editor, QPoint(0, cut->height())).y();
        QVERIFY2(gap >= 16, qPrintable(QString("Statistics gap: %1").arg(gap)));
        editor.findChild<QSpinBox *>("StaticCutCoordinate")->setValue(20);
        editor.findChild<QToolButton *>("StaticSplitExact")->click();
        QCOMPARE(readStatistics()["groups"], locale.toString(2));
        QCOMPARE(readStatistics()["init"], locale.toString(2));
        auto *before = editor.findChild<QToolButton *>("StaticPreviewBefore");
        auto *after = editor.findChild<QToolButton *>("StaticPreviewAfter");
        before->click(); QCOMPARE(readStatistics(), baseline);
        after->click(); QCOMPARE(readStatistics()["regions"], locale.toString(2));
        editor.findChild<QToolButton *>("StaticExcludeEmpty")->click();
        const auto optimized = readStatistics();
        QCOMPARE(optimized["excluded"], locale.toString(1)); QCOMPARE(optimized["after"], locale.toString(400));
        QCOMPARE(optimized["saved"], locale.toString(400)); QCOMPARE(optimized["bits"], locale.toString(1200));
        QCOMPARE(optimized["uart"], locale.toString(400));
        editor.grab().save(QCoreApplication::applicationDirPath() + "/static-statistics-after.png");
        before->click(); QCOMPARE(readStatistics(), baseline);
        editor.grab().save(QCoreApplication::applicationDirPath() + "/static-statistics-before.png");
        editor.findChild<QToolButton *>("StaticDraftUndo")->click(); QCOMPARE(readStatistics(), baseline);
        editor.findChild<QToolButton *>("StaticDraftRedo")->click(); QCOMPARE(readStatistics(), baseline);
        // Returning to a suspended draft must retain the original numeric snapshot.
        QVERIFY(p->addObject("rectangle") >= 0); editor.setSelectedObjects({0}); QVERIFY(!editor.draft());
        editor.setSelectedObjects({1}); QVERIFY(editor.editing()); QCOMPARE(readStatistics(), baseline);
        after->click(); QCOMPARE(readStatistics(), optimized);
        QVERIFY(editor.applyEditing());
        editor.beginEditing(); before->click(); QCOMPARE(readStatistics(), optimized);
        editor.cancelEditing();
    }
    void staticEditorSourceReuseAndLifetime() {
        auto *p = ProjectManager::instance(); p->createNewProject("Source reuse", 320, 240, Qt::black);
        QVERIFY(p->addObject("staticgroup") >= 0);
        auto source = p->getObjectAt(0); auto *group = static_cast<StaticGroupObject *>(source.data());
        QImage mask(32, 24, QImage::Format_ARGB32); mask.fill(Qt::white);
        group->states = {{10, 20, 32, 24, 0, Qt::white, true}}; group->maskImages = {mask};
        StaticImageEditorPanel editor; editor.resize(1000, 700); editor.show(); editor.setSelectedObjects({0});
        const auto held = editor.draft()->regions[0].masks[0].data;
        for (int i = 0; i < 50; ++i) {
            source->moveBy(1, 1); editor.setSelectedObjects({0});
            QCOMPARE(static_cast<const void *>(editor.draft()->regions[0].masks[0].data.constData()), static_cast<const void *>(held.constData()));
        }
        group->states[0].color = Qt::red; editor.setSelectedObjects({0});
        QCOMPARE(editor.draft()->regions[0].masks[0].color, QColor(Qt::red));
        group->maskImages[0].setPixelColor(0, 0, Qt::transparent); editor.setSelectedObjects({0});
        QCOMPARE(editor.draft()->regions[0].masks[0].data[0], char(0));
        editor.beginEditing(); QVERIFY(source->isStaticImageEditing());
        const auto weak = source.toWeakRef(); source.clear();
        QVERIFY(p->createNewProject("Release previous sources", 320, 240, Qt::black));
        editor.hide(); editor.setSelectedObjects({});
        QVERIFY(!editor.draft()); QVERIFY(weak.isNull());
        QVERIFY(p->addObject("staticgroup") >= 0); source = p->getObjectAt(0);
        auto *closing = new StaticImageEditorPanel; closing->show(); closing->setSelectedObjects({0}); closing->beginEditing();
        QSignalSpy changed(source.data(), &BaseObject::changed); changed.clear();
        QPointer<StaticImageCanvas> child = closing->findChild<StaticImageCanvas *>("StaticPartitionCanvas");
        delete closing;
        QVERIFY(child.isNull()); QVERIFY(!source->isStaticImageEditing()); QCOMPARE(changed.count(), 0);
    }
    void optimizedPreviewTracksDirectContentEdits() {
        OptimizedStaticImageObject object;
        object.document.size = QSize(4, 4); object.document.originalCells = 16;
        StaticImageRegion region; region.rect = QRect(0, 0, 4, 4);
        region.masks = {StaticImageMask{region.rect, Qt::red, QByteArray(16, 7), true}};
        object.document.regions = {region};
        auto render = [&] { QImage frame(12, 12, QImage::Format_ARGB32); frame.fill(Qt::transparent); QPainter painter(&frame); object.draw(painter); painter.end(); return frame; };
        QCOMPARE(render().pixelColor(0, 0), QColor(Qt::red));
        object.document.regions[0].masks[0].color = Qt::blue;
        QCOMPARE(render().pixelColor(0, 0), QColor(Qt::blue));
        object.moveBy(3, 4); QCOMPARE(render().pixelColor(3, 4), QColor(Qt::blue));
        object.document.regions[0].masks[0].data[0] = 0;
        QCOMPARE(render().pixelColor(3, 4).alpha(), 0);
        QVERIFY(object.documentValidationError().isEmpty());
        object.document.regions[0].masks[0].data[1] = 8;
        QVERIFY(!object.documentValidationError().isEmpty());
        object.document.regions[0].masks[0].data[1] = 7;
        QVERIFY(object.documentValidationError().isEmpty());
        object.document.nextId = 0; QVERIFY(!object.documentValidationError().isEmpty());
        object.document.nextId = 2; QVERIFY(object.documentValidationError().isEmpty());
        object.x = 4096; QVERIFY(!FpgaResourceLimits::inspect(object).errors.isEmpty());
        object.x = 0; QVERIFY(FpgaResourceLimits::inspect(object).errors.isEmpty());
    }
    void staticEditorIconToolbarAndBrushSize() {
        auto *p = ProjectManager::instance(); p->createNewProject("Brush controls", 100, 100, Qt::black);
        QVERIFY(p->addObject("staticgroup") >= 0);
        auto *group = static_cast<StaticGroupObject *>(p->getObjectAt(0).data());
        QImage image(40, 40, QImage::Format_ARGB32); image.fill(Qt::white);
        group->states = {{0, 0, 40, 40, 0, Qt::white, true}}; group->maskImages = {image};
        StaticImageEditorPanel editor; editor.resize(1240, 900); editor.show(); editor.setSelectedObjects({0}); editor.beginEditing();
        QTest::qWait(5);
        auto *statsScroll = editor.findChild<QScrollArea *>("StaticStatsScroll"); QVERIFY(statsScroll);
        QCOMPARE(statsScroll->verticalScrollBar()->maximum(), 0);
        QVERIFY(editor.grab().save(QCoreApplication::applicationDirPath() + "/static-editor-overview.png"));
        auto *controls = editor.findChild<QWidget *>("StaticEraserControls"); QVERIFY(controls);
        QVERIFY(!controls->isVisible());
        const auto toolbarTop = editor.findChild<QToolButton *>("StaticDraftUndo")->mapTo(&editor, QPoint()).y();
        const auto titleLeft = editor.findChild<QLabel *>("StaticEditorTitle")->mapTo(&editor, QPoint()).x();
        QVERIFY(QFile::exists(":/icons/icons/list/optimized.svg"));
        QVERIFY(!QFile::exists(":/icons/icons/static-editor/optimized.svg"));
        QVERIFY(!QIcon(":/icons/icons/static-editor/merge-masks.svg").isNull());
        QVERIFY(editor.findChildren<QLabel *>("StaticToolGroupTitle").isEmpty());
        auto *cut = editor.findChild<QFrame *>("StaticCutCard"); QVERIFY(cut);
        for (auto *label : cut->findChildren<QLabel *>()) QVERIFY(label->text() != "Разрез");
        for (const auto *name : {"StaticPreviewBefore", "StaticPreviewAfter"}) {
            auto *button = editor.findChild<QToolButton *>(name); QVERIFY(button);
            QVERIFY(button->text().isEmpty()); QVERIFY(!button->icon().isNull()); QCOMPARE(button->size(), QSize(44, 44));
        }
        auto *overview = editor.findChild<StaticImageCanvas *>("StaticPartitionCanvas");
        const QRect overviewGeometry(overview->mapTo(&editor, QPoint()), overview->size());
        const auto viewPosition = editor.findChild<QToolButton *>("StaticPreviewBefore")->mapTo(&editor, QPoint());
        QTest::mouseDClick(overview, Qt::LeftButton, Qt::NoModifier, overview->imageTransform().map(QPointF(8, 8)).toPoint()); QTest::qWait(190);
        auto *canvas = editor.findChild<StaticImageCanvas *>("StaticMaskCanvas");
        QTRY_COMPARE_WITH_TIMEOUT(QRect(canvas->mapTo(&editor, QPoint()), canvas->size()), overviewGeometry, 2000);
        QCOMPARE(editor.findChild<QToolButton *>("StaticPreviewBefore")->mapTo(&editor, QPoint()), viewPosition);
        auto *slider = editor.findChild<QSlider *>("StaticEraserSlider");
        auto *value = editor.findChild<QLabel *>("StaticEraserValue");
        QVERIFY(slider && value && slider->isEnabled());
        QCOMPARE(slider->minimum(), 1); QCOMPARE(slider->maximum(), 10);
        slider->setValue(3); QCOMPARE(value->text(), QString("3 px"));
        auto *eraser = editor.findChild<QToolButton *>("StaticEraser");
        QVERIFY(controls->isVisible()); QCOMPARE(controls->parentWidget(), eraser->parentWidget());
        QCOMPARE(slider->height(), eraser->height());
        const auto shot = editor.grab();
        const QPointF corner = slider->mapTo(&editor, QPoint(4, 4));
        QCOMPARE(shot.toImage().pixelColor((corner * shot.devicePixelRatio()).toPoint()),
                 AppearanceManager::instance()->color("panel"));
        auto *select = editor.findChild<QToolButton *>("StaticSelectTool");
        auto *merge = editor.findChild<QToolButton *>("StaticMaskShapeBuilder");
        QCOMPARE(merge->geometry().left() - select->geometry().right() - 1, 4);
        QCOMPARE(eraser->geometry().left() - merge->geometry().right() - 1, 4);
        QVERIFY(controls->geometry().left() > eraser->geometry().right());
        QVERIFY(qAbs(controls->geometry().center().y() - eraser->geometry().center().y()) <= 1);
        QCOMPARE(editor.findChild<QToolButton *>("StaticDraftUndo")->mapTo(&editor, QPoint()).y(), toolbarTop);
        QCOMPARE(editor.findChild<QLabel *>("StaticEditorTitle")->mapTo(&editor, QPoint()).x(), titleLeft);
        auto *isolate = editor.findChild<QToolButton *>("StaticIsolateMask");
        for (const auto *name : {"StaticMaskColor", "StaticMergeMasks"}) {
            auto *button = editor.findChild<QToolButton *>(name); QVERIFY(button);
            QCOMPARE(button->parentWidget(), isolate->parentWidget());
            QCOMPARE(button->geometry().top(), isolate->geometry().top());
            QCOMPARE(button->size(), isolate->size());
        }
        eraser->click(); QVERIFY(slider->isVisible());
        slider->setValue(5);
        QTest::keyClick(canvas, Qt::Key_BracketRight); QCOMPARE(slider->value(), 6);
        QTest::keyClick(canvas, Qt::Key_BracketLeft); QCOMPARE(slider->value(), 5);
        QWheelEvent wheel(QPointF(100, 100), QPointF(canvas->mapToGlobal(QPoint(100, 100))), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
        const auto zoom = canvas->imageTransform().m11(); QApplication::sendEvent(canvas, &wheel);
        QCOMPARE(slider->value(), 6); QCOMPARE(canvas->imageTransform().m11(), zoom);
        slider->setValue(3);
        const auto point = canvas->imageTransform().map(QPointF(8.5, 8.5)).toPoint();
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(editor.draft()->regions[0].masks[0].analyze().pixels, 1600 - 9);
        editor.findChild<QToolButton *>("StaticDraftUndo")->click(); QCOMPARE(editor.draft()->regions[0].masks[0].analyze().pixels, 1600);
        editor.grab().save(QCoreApplication::applicationDirPath() + "/static-editor-brush-controls.png");
        editor.resize(680, 460); QTest::qWait(5);
        for (auto *button : editor.findChildren<QAbstractButton *>())
            if (button->isVisible()) QVERIFY(editor.rect().contains(QRect(button->mapTo(&editor, QPoint()), button->size())));
        editor.grab().save(QCoreApplication::applicationDirPath() + "/static-editor-brush-compact.png");
        editor.findChild<QToolButton *>("StaticPartBack")->click(); QTest::qWait(190);
        QVERIFY(!controls->isVisible());
        QVERIFY(statsScroll->verticalScrollBar()->maximum() > 0);
        for (auto *label : editor.findChildren<QLabel *>("StaticStatValue")) {
            const int right = label->mapTo(statsScroll->viewport(), QPoint(label->width(), 0)).x();
            QVERIFY(right <= statsScroll->viewport()->width() - 12);
        }
        QCOMPARE(editor.findChild<QToolButton *>("StaticDraftUndo")->mapTo(&editor, QPoint()).y(), toolbarTop);
        editor.cancelEditing();
    }
    void staticMaskAnalysisAndEraseModel() {
        StaticImageDocument document; document.size = QSize(40, 20); document.originalCells = 1600;
        StaticImageRegion region; region.rect = QRect(0, 0, 40, 20);
        StaticImageMask mask{region.rect, Qt::white, QByteArray(800, 0), true};
        for (int y = 5; y < 10; ++y) for (int x = 5; x < 11; ++x) mask.data[y * 40 + x] = 7;
        mask.data[39] = 1; // A faint isolated pixel expands the allocation far beyond the main shape.
        region.masks = {mask, StaticImageMask{region.rect, Qt::blue, QByteArray(800, 7), true}};
        document.regions = {region};
        const auto analysis = mask.analyze();
        QCOMPARE(analysis.pixels, 31); QCOMPARE(analysis.components, 2);
        QCOMPARE(analysis.bounds, QRect(5, 0, 35, 10));
        QVERIFY(document.eraseMasks(0, {0}, {39.5, .5}, {39.5, .5}, 1));
        QCOMPARE(document.regions[0].masks[0].analyze().bounds, QRect(5, 5, 6, 5));
        QCOMPARE(document.regions[0].masks[0].rect, region.rect);
        QCOMPARE(document.regions[0].masks[1].data, QByteArray(800, 7));
        QVERIFY(!document.eraseMasks(0, {0}, {39.5, .5}, {39.5, .5}, 1));
        // Zero still blocks lower-priority init inside the original allocation.
        QCOMPARE(document.render().pixelColor(39, 0).alpha(), 0);
        QVERIFY(document.validate());
        QVERIFY(document.eraseMasks(0, {0}, {-10000, 7.5}, {10000, 7.5}, 1));
        for (int x = 0; x < 40; ++x) QCOMPARE(document.regions[0].masks[0].data[7 * 40 + x], char(0));
        mask.data.fill(0); mask.data[0] = 7; mask.data[41] = 7;
        QCOMPARE(mask.analyze().components, 1); // Diagonal antialias pixels form the same component.
    }
    void eraserRangeTracksImageDimensions() {
        StaticImageDocument document;
        for (const auto &sample : QList<QPair<QSize, int>>{{{1, 1}, 1}, {{3, 200}, 1}, {{20, 40}, 5}, {{400, 800}, 100}}) {
            document.size = sample.first;
            QCOMPARE(document.maximumEraserSize(), sample.second);
        }
        StaticImageRegion region; region.rect = QRect(0, 0, 400, 800);
        region.masks = {StaticImageMask{region.rect, Qt::white, QByteArray(400 * 800, 7), true}};
        document.regions = {region};
        QVERIFY(!document.eraseMasks(0, {0}, {200.5, 400.5}, {200.5, 400.5}, 101));
        QVERIFY(document.eraseMasks(0, {0}, {200.5, 400.5}, {200.5, 400.5}, 100));
        QCOMPARE(document.regions[0].masks[0].analyze().pixels, qint64(400 * 800 - 100 * 100));
        document.regions[0].masks[0].data.fill(7);
        QVERIFY(document.eraseMasks(0, {0}, {100.5, 300.5}, {300.5, 500.5}, 100));
        // Диагональный проход: 100² в первом отпечатке и по 199 новых пикселей на шаг.
        QCOMPARE(document.regions[0].masks[0].analyze().pixels, qint64(400 * 800 - 100 * 100 - 200 * 199));
        StaticImageCanvas canvas; canvas.resize(600, 600); canvas.setDocument(&document, 0);
        QSignalSpy changed(&canvas, &StaticImageCanvas::brushSizeChanged);
        canvas.setBrushSize(200); QCOMPARE(changed.last().first().toInt(), 100);
        StaticImageDocument small; small.size = QSize(4, 4);
        canvas.setDocument(&small); QCOMPARE(changed.last().first().toInt(), 1);
    }
    void settingsFieldsShareColumns() {
        SettingsWindow window; QVERIFY(window.width() < 1280); window.show();
        auto *navigation = window.findChild<QListWidget *>("SettingsNavigationList"); QVERIFY(navigation);
        navigation->setCurrentRow(1); QTest::qWait(5);
        auto *hotkeys = window.findChild<QScrollArea *>("HotkeysScrollArea"); QVERIFY(hotkeys);
        auto *form = qobject_cast<QFormLayout *>(hotkeys->widget()->layout()); QVERIFY(form);
        QVERIFY2(window.width() < 1280, qPrintable(QString::number(window.width())));
        QWidget *firstCut = nullptr;
        int fieldX = -1;
        for (int row = 0; row < form->rowCount(); ++row) {
            auto *labelItem = form->itemAt(row, QFormLayout::LabelRole);
            auto *fieldItem = form->itemAt(row, QFormLayout::FieldRole);
            if (!labelItem || !fieldItem) continue;
            auto *label = qobject_cast<QLabel *>(labelItem->widget());
            auto *field = fieldItem->widget();
            if (!label || !field) continue;
            auto *shortcut = qobject_cast<QLabel *>(field); QVERIFY(shortcut);
            QVERIFY(!shortcut->wordWrap());
            QVERIFY(shortcut->width() >= shortcut->minimumSizeHint().width());
            if (fieldX < 0) fieldX = field->x();
            QCOMPARE(field->x(), fieldX);
            QVERIFY(field->x() >= label->geometry().right());
            QVERIFY(qAbs(field->geometry().center().y() - label->geometry().center().y()) <= 1);
            if (label->text() == "Разрез на месте:") firstCut = label;
        }
        QVERIFY(firstCut);
        QCOMPARE(hotkeys->horizontalScrollBar()->maximum(), 0);
        hotkeys->verticalScrollBar()->setValue(firstCut->y() - 15); QTest::qWait(5);
        QVERIFY(window.grab().save(QCoreApplication::applicationDirPath() + "/settings-hotkeys-columns.png"));
        navigation->setCurrentRow(0);
        for (int width : {1100, 820, 720}) {
            window.resize(width, 900); QTest::qWait(5);
            auto *reference = window.findChild<QSpinBox *>("FastMoveStepSpin"); QVERIFY(reference);
            auto *referenceForm = qobject_cast<QFormLayout *>(reference->parentWidget()->layout()); QVERIFY(referenceForm);
            auto *referenceLabel = referenceForm->labelForField(reference); QVERIFY(referenceLabel);
            for (const auto *name : {"FpgaParameterArraySizeSpin", "StaticGroupPixelsSpin", "StaticGroupElementsSpin", "SymbolPixelsSpin", "GridStepSpin"}) {
                auto *field = window.findChild<QSpinBox *>(name); QVERIFY(field);
                QCOMPARE(field->mapTo(&window, QPoint()).x(), reference->mapTo(&window, QPoint()).x());
                QVERIFY2(field->size() == reference->size(), qPrintable(QString("window=%1 field=%2 actual=%3x%4 reference=%5x%6")
                    .arg(width).arg(name).arg(field->width()).arg(field->height()).arg(reference->width()).arg(reference->height())));
                QVERIFY(field->alignment().testFlag(Qt::AlignLeft));
                auto *form = qobject_cast<QFormLayout *>(field->parentWidget()->layout()); QVERIFY(form);
                auto *label = form->labelForField(field); QVERIFY(label);
                QCOMPARE(label->mapTo(&window, QPoint()).x(), referenceLabel->mapTo(&window, QPoint()).x());
            }
            window.grab().save(QCoreApplication::applicationDirPath() + QString("/settings-columns-%1.png").arg(width));
        }
    }
    void staticEditorExactCutsExtendAndPan() {
        auto *p = ProjectManager::instance(); p->createNewProject("Precise cuts", 100, 100, Qt::black);
        QVERIFY(p->addObject("staticgroup") >= 0);
        auto *group = static_cast<StaticGroupObject *>(p->getObjectAt(0).data());
        QImage image(40, 30, QImage::Format_ARGB32); image.fill(Qt::white);
        group->states = {{0, 0, 40, 30, 0, Qt::white, true}}; group->maskImages = {image};
        StaticImageEditorPanel editor; editor.resize(1100, 760); editor.show(); editor.setSelectedObjects({0}); editor.beginEditing();
        auto *canvas = editor.findChild<StaticImageCanvas *>("StaticPartitionCanvas"); QVERIFY(canvas);
        auto *axis = editor.findChild<QComboBox *>("StaticCutAxis");
        auto *coordinate = editor.findChild<QSpinBox *>("StaticCutCoordinate");
        auto *regions = editor.findChild<QComboBox *>("StaticCutRegion");
        auto *split = editor.findChild<QToolButton *>("StaticSplitExact");
        QVERIFY(axis && coordinate && regions && split);
        axis->setCurrentIndex(axis->findData(int(Qt::Horizontal))); coordinate->setValue(15); split->click();
        QCOMPARE(editor.draft()->regions.size(), 2);
        axis->setCurrentIndex(axis->findData(int(Qt::Vertical))); coordinate->setValue(10); split->click();
        QCOMPARE(editor.draft()->regions.size(), 3);
        // Extend an existing segment from anywhere on it, rather than removing its boundary.
        auto point = [&](double x, double y) { return canvas->imageTransform().map(QPointF(x, y)).toPoint(); };
        editor.findChild<QToolButton *>("StaticExtendCut")->click();
        QTest::mouseMove(canvas, point(10, 7));
        editor.grab().save(QCoreApplication::applicationDirPath() + "/static-editor-extension.png");
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, point(10, 7));
        QCOMPARE(editor.draft()->regions.size(), 4);
        QCOMPARE(editor.draft()->regions[2].rect, QRect(0, 15, 10, 15));
        QCOMPARE(editor.draft()->regions[3].rect, QRect(10, 15, 30, 15));
        editor.findChild<QToolButton *>("StaticDraftUndo")->click(); QCOMPARE(editor.draft()->regions.size(), 3);
        auto *before = editor.findChild<QToolButton *>("StaticPreviewBefore");
        auto *after = editor.findChild<QToolButton *>("StaticPreviewAfter");
        before->click(); QVERIFY(before->isChecked()); QVERIFY(!after->isChecked()); QVERIFY(!split->isEnabled());
        const int count = editor.draft()->regions.size(); QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, point(10, 7));
        QCOMPARE(editor.draft()->regions.size(), count);
        after->click(); QVERIFY(after->isChecked()); QVERIFY(split->isEnabled());
        editor.findChild<QToolButton *>("StaticPan")->click();
        const auto original = canvas->imageTransform(); const QPoint start = point(20, 20), delta(32, 24);
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, start);
        QMouseEvent move(QEvent::MouseMove, QPointF(start + delta), QPointF(canvas->mapToGlobal(start + delta)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &move); QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, start + delta);
        QCOMPARE(canvas->imageTransform().map(QPointF(20, 20)) - original.map(QPointF(20, 20)), QPointF(delta));
        editor.findChild<QToolButton *>("StaticSelectTool")->click();
        const auto pan = canvas->imageTransform(); QTest::keyPress(canvas, Qt::Key_Space);
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, start);
        QApplication::sendEvent(canvas, &move); QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, start + delta);
        QTest::keyRelease(canvas, Qt::Key_Space);
        QCOMPARE(canvas->imageTransform().map(QPointF()) - pan.map(QPointF()), QPointF(delta));
        const auto trackpadStart = canvas->imageTransform();
        QWheelEvent scroll(QPointF(start), QPointF(canvas->mapToGlobal(start)), QPoint(12, -8), QPoint(),
                           Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
        QApplication::sendEvent(canvas, &scroll);
        QCOMPARE(canvas->imageTransform().map(QPointF()) - trackpadStart.map(QPointF()), QPointF(12, -8));
        QWheelEvent zoom(QPointF(start), QPointF(canvas->mapToGlobal(start)), QPoint(0, 20), QPoint(),
                         Qt::NoButton, Qt::ControlModifier, Qt::ScrollUpdate, false);
        QApplication::sendEvent(canvas, &zoom);
        QVERIFY(canvas->imageTransform().m11() > trackpadStart.m11());
        editor.cancelEditing();
    }
    void staticEditorEraserUndoAndComparison() {
        auto *p = ProjectManager::instance(); p->createNewProject("Eraser", 100, 100, Qt::black);
        QVERIFY(p->addObject("staticgroup") >= 0);
        auto *group = static_cast<StaticGroupObject *>(p->getObjectAt(0).data());
        QImage image(40, 20, QImage::Format_ARGB32); image.fill(Qt::transparent);
        { QPainter painter(&image); painter.fillRect(5, 5, 6, 5, Qt::white); }
        image.setPixelColor(39, 0, QColor(255, 255, 255, 36));
        group->states = {{0, 0, 40, 20, 0, Qt::white, true}}; group->maskImages = {image};
        StaticImageEditorPanel editor; editor.resize(1100, 760); editor.show(); editor.setSelectedObjects({0}); editor.beginEditing();
        auto *overview = editor.findChild<StaticImageCanvas *>("StaticPartitionCanvas");
        QTest::mouseDClick(overview, Qt::LeftButton, Qt::NoModifier, overview->imageTransform().map(QPointF(8, 7)).toPoint()); QTest::qWait(190);
        auto *canvas = editor.findChild<StaticImageCanvas *>("StaticMaskCanvas"); QVERIFY(canvas);
        editor.findChild<QToolButton *>("StaticFit")->click();
        auto point = [&](double x, double y) { return canvas->imageTransform().map(QPointF(x, y)).toPoint(); };
        auto *eraser = editor.findChild<QToolButton *>("StaticEraser"); eraser->click();
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, point(39.5, .5));
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, point(39.5, .5));
        QCOMPARE(editor.draft()->regions[0].masks[0].data[39], char(0));
        editor.findChild<QToolButton *>("StaticDraftUndo")->click();
        QCOMPARE(editor.draft()->regions[0].masks[0].data[39], char(1));
        editor.findChild<QToolButton *>("StaticDraftRedo")->click();
        QCOMPARE(editor.draft()->regions[0].masks[0].data[39], char(0));
        // Cancel a partially painted stroke: neither data nor history is committed.
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, point(7.5, 7.5)); QTest::keyClick(canvas, Qt::Key_Escape);
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, point(7.5, 7.5));
        QCOMPARE(editor.draft()->regions[0].masks[0].data[7 * 40 + 7], char(7));
        auto *before = editor.findChild<QToolButton *>("StaticPreviewBefore"); before->click();
        const auto originalPreview = canvas->grab().toImage();
        QVERIFY(!eraser->isEnabled());
        editor.findChild<QToolButton *>("StaticPreviewAfter")->click();
        const auto editedPreview = canvas->grab().toImage(); QVERIFY(originalPreview != editedPreview);
        QVERIFY(!editor.findChild<QLabel *>("StaticEditorHint")->isVisible());
        QVERIFY(!editor.findChild<QLabel *>("StaticEditorNote"));
        // Stored mask bytes and dimensions survive editor XML and the hardware compilation path.
        editor.findChild<QToolButton *>("StaticPartBack")->click(); QTest::qWait(190);
        QVERIFY(editor.applyEditing());
        QTemporaryDir temporary; QVERIFY(p->saveToFile(temporary.filePath("erased.xml")));
        QVERIFY(p->loadFromFile(temporary.filePath("erased.xml")));
        auto result = qSharedPointerDynamicCast<OptimizedStaticImageObject>(p->getObjectAt(0)); QVERIFY(result);
        QCOMPARE(result->document.regions[0].masks[0].data[39], char(0));
        QCOMPARE(result->document.regions[0].masks[0].rect, QRect(0, 0, 40, 20));
    }
    void staticEditorTargetedCutsAndHover() {
        StaticImageDocument document;
        document.size = QSize(90, 30);
        StaticImageRegion region;
        region.rect = QRect(0, 0, 90, 30);
        document.regions = {region};
        QVERIFY(document.split(0, Qt::Vertical, 30));
        QVERIFY(document.split(1, Qt::Vertical, 60));
        StaticImageCanvas canvas;
        canvas.resize(760, 430); canvas.show(); canvas.setDocument(&document); canvas.setEditable(true);
        QSignalSpy cuts(&canvas, &StaticImageCanvas::splitRequested);
        auto point = [&](int x, int y) { return canvas.imageTransform().map(QPointF(x, y)).toPoint(); };
        auto move = [&](QPoint p, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            QMouseEvent event(QEvent::MouseMove, QPointF(p), QPointF(canvas.mapToGlobal(p)),
                              Qt::NoButton, Qt::LeftButton, modifiers);
            QApplication::sendEvent(&canvas, &event);
        };
        // The same horizontal guide can reach the rightmost of three columns.
        move(point(15, 15));
        QPoint handle(qRound(canvas.verticalRulerRect().center().x()), point(0, 15).y());
        QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, handle);
        move(point(75, 15));
        QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, point(75, 15));
        QCOMPARE(cuts.size(), 1); QCOMPARE(cuts[0][0].toInt(), 2);
        QCOMPARE(cuts[0][1].value<Qt::Orientation>(), Qt::Horizontal); QCOMPARE(cuts[0][2].toInt(), 15);
        // Shift keeps the original column even when the pointer crosses another one.
        move(point(15, 15));
        QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, handle);
        move(point(75, 15), Qt::ShiftModifier);
        QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::ShiftModifier, point(75, 15));
        QCOMPARE(cuts.size(), 2); QCOMPARE(cuts[1][0].toInt(), 0);
        // A local shortcut needs no trip to the ruler.
        move(point(75, 10)); QTest::keyPress(&canvas, Qt::Key_H);
        QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, point(75, 10));
        // Refreshing the preview after a cut must preserve a physically held shortcut.
        canvas.setDocument(&document);
        QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, point(75, 20));
        QTest::keyRelease(&canvas, Qt::Key_H);
        QCOMPARE(cuts.size(), 4); QCOMPARE(cuts[2][0].toInt(), 2); QCOMPARE(cuts[2][2].toInt(), 10);
        QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, handle);
        move(point(75, 20)); QTest::keyClick(&canvas, Qt::Key_Escape);
        QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, point(75, 20));
        QCOMPARE(cuts.size(), 4);
        canvas.setDocument(&document);
        const auto before = canvas.grab().toImage();
        move(point(75, 15)); QVERIFY(canvas.grab().toImage() != before);
        QEvent leave(QEvent::Leave); QApplication::sendEvent(&canvas, &leave);
        QCOMPARE(canvas.grab().toImage(), before);
        const auto box = canvas.imageTransform().mapRect(QRectF(QPointF(), QSizeF(document.size)));
        QCOMPARE(canvas.horizontalRulerRect().bottom(), box.top());
        QCOMPARE(canvas.verticalRulerRect().right(), box.left());
        // Dropping outside the image cancels, and a one-pixel region cannot be cut.
        QTest::mousePress(&canvas, Qt::LeftButton, Qt::NoModifier, handle);
        move(QPoint(2, 2)); QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
        QCOMPARE(cuts.size(), 4);
        document.size = QSize(1, 1); document.regions = {region}; document.regions[0].rect = QRect(0, 0, 1, 1);
        canvas.setDocument(&document); move(point(0, 0)); QTest::keyPress(&canvas, Qt::Key_V);
        QTest::mouseClick(&canvas, Qt::LeftButton, Qt::NoModifier, point(0, 0)); QTest::keyRelease(&canvas, Qt::Key_V);
        QCOMPARE(cuts.size(), 4);
    }
    void staticCutsPreservePixelsAndAreAtomic() {
        StaticImageDocument source; source.size = QSize(100, 60);
        StaticImageRegion region; region.rect = QRect(QPoint(), source.size);
        QByteArray levels(6000, 0);
        for (int i = 0; i < levels.size(); ++i) levels[i] = char(i % 8);
        region.masks = {{region.rect, QColor("#abcdef"), levels, true}};
        source.regions = {region}; source.originalCells = source.cells();
        const auto image = source.render();
        QVERIFY(source.split(0, Qt::Horizontal, 30));
        auto local = source;
        QVERIFY(local.splitCuts(0, Qt::Vertical, 20, false, false));
        QCOMPARE(local.regions.size(), 3); QCOMPARE(local.regions.last().rect, QRect(0, 30, 100, 30));
        for (bool through : {false, true}) for (bool symmetric : {false, true}) {
            auto document = source;
            QVERIFY(document.splitCuts(0, Qt::Vertical, 20, through, symmetric));
            QCOMPARE(document.regions.size(), 2 + (through ? 2 : 1) * (symmetric ? 2 : 1));
            QCOMPARE(document.render(), image); QCOMPARE(document.cells(), source.cells());
            QString error; QVERIFY2(document.validate(&error), qPrintable(error));
        }
        auto centered = source;
        QVERIFY(centered.splitCuts(0, Qt::Vertical, 50, true, true));
        QCOMPARE(centered.regions.size(), 4); // Центральный разрез не дублируется.
        auto horizontal = source;
        QVERIFY(horizontal.splitCuts(0, Qt::Horizontal, 10, true, true));
        QCOMPARE(horizontal.regions.size(), 4); QCOMPARE(horizontal.render(), image);
        // Зеркальный разрез, уже совпавший с границей, не мешает основному.
        auto existing = source; QVERIFY(existing.split(0, Qt::Vertical, 80));
        QVERIFY(existing.splitCuts(0, Qt::Vertical, 20, false, true));
        QCOMPARE(existing.regions.size(), 4); QCOMPARE(existing.render(), image);
        // Если второй разрез превышает лимит, первый также не должен применяться.
        StaticImageDocument full; full.size = QSize(8190, 2); full.nextId = 4096;
        for (int i = 0; i < 4095; ++i) {
            StaticImageRegion part; part.id = i + 1; part.rect = QRect(i * 2, 0, 2, 2);
            full.regions.append(part);
        }
        QVERIFY(!full.splitCuts(0, Qt::Horizontal, 1, true, false));
        QCOMPARE(full.regions.size(), 4095); QCOMPARE(full.nextId, 4096);
        for (const auto &part : full.regions) QCOMPARE(part.rect.height(), 2);
    }
    void staticEditorFourRulersAndCutModifiers() {
        auto *project = ProjectManager::instance();
        project->createNewProject("Four rulers", 200, 120, Qt::black);
        QVERIFY(project->addObject("staticgroup") >= 0);
        auto *group = static_cast<StaticGroupObject *>(project->getObjectAt(0).data());
        QImage mask(100, 60, QImage::Format_ARGB32); mask.fill(Qt::white);
        group->states = {{0, 0, 100, 60, 0, Qt::white, true}}; group->maskImages = {mask};
        StaticImageEditorPanel editor; editor.resize(1200, 820); editor.show();
        editor.setSelectedObjects({0}); editor.beginEditing(); QTest::qWait(5);
        auto *canvas = editor.findChild<StaticImageCanvas *>("StaticPartitionCanvas"); QVERIFY(canvas);
        auto *undo = editor.findChild<QToolButton *>("StaticDraftUndo"); QVERIFY(undo);
        auto *redo = editor.findChild<QToolButton *>("StaticDraftRedo"); QVERIFY(redo);
        auto point = [&](int x, int y) { return canvas->imageTransform().map(QPointF(x, y)).toPoint(); };
        auto drag = [&](bool vertical, bool opposite, int coordinate, QPoint target, Qt::KeyboardModifiers modifiers) {
            const auto ruler = vertical ? canvas->horizontalRulerRect(opposite) : canvas->verticalRulerRect(opposite);
            const auto at = point(coordinate, coordinate);
            const QPoint handle = vertical ? QPoint(at.x(), qRound(ruler.center().y()))
                                          : QPoint(qRound(ruler.center().x()), at.y());
            QTest::mousePress(canvas, Qt::LeftButton, modifiers, handle);
            QMouseEvent move(QEvent::MouseMove, target, canvas->mapToGlobal(target),
                             Qt::NoButton, Qt::LeftButton, modifiers);
            QApplication::sendEvent(canvas, &move);
            QTest::mouseRelease(canvas, Qt::LeftButton, modifiers, target);
        };
        const auto box = canvas->imageTransform().mapRect(QRectF(0, 0, 100, 60));
        QCOMPARE(canvas->horizontalRulerRect().bottom(), box.top());
        QCOMPARE(canvas->horizontalRulerRect(true).top(), box.bottom());
        QCOMPARE(canvas->verticalRulerRect().right(), box.left());
        QCOMPARE(canvas->verticalRulerRect(true).left(), box.right());
        for (const auto ruler : {canvas->horizontalRulerRect(), canvas->horizontalRulerRect(true),
                                canvas->verticalRulerRect(), canvas->verticalRulerRect(true)})
            QVERIFY(QRectF(canvas->rect()).contains(ruler));
        const auto before = editor.draft()->render();
        drag(false, false, 30, point(50, 30), Qt::NoModifier); // Левая линейка.
        QCOMPARE(editor.draft()->regions.size(), 2);
        drag(true, true, 20, point(20, 15), Qt::ControlModifier | Qt::AltModifier); // Нижняя.
        QCOMPARE(editor.draft()->regions.size(), 6);
        QCOMPARE(editor.draft()->render(), before);
        QVERIFY(editor.grab().save(QCoreApplication::applicationDirPath() + "/static-four-rulers.png"));
        undo->click(); QCOMPARE(editor.draft()->regions.size(), 2);
        redo->click(); QCOMPARE(editor.draft()->regions.size(), 6);
        undo->click();
        drag(false, true, 10, point(20, 10), Qt::AltModifier); // Правая, зеркальная пара.
        QCOMPARE(editor.draft()->regions.size(), 4);
        undo->click(); QCOMPARE(editor.draft()->regions.size(), 2);
        drag(true, false, 20, point(20, 15), Qt::ControlModifier); // Верхняя, насквозь.
        QCOMPARE(editor.draft()->regions.size(), 4);
        undo->click();
        drag(true, true, 20, point(20, 15), Qt::NoModifier); // Обычный локальный разрез.
        QCOMPARE(editor.draft()->regions.size(), 3);
        undo->click(); QCOMPARE(editor.draft()->regions.size(), 2);
        drag(true, true, 20, QPoint(2, 2), Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(editor.draft()->regions.size(), 2);
        // Модификаторы меняют предпросмотр даже без движения мыши.
        const auto target = point(20, 15);
        const QPoint handle(target.x(), qRound(canvas->horizontalRulerRect(true).center().y()));
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, handle);
        QMouseEvent move(QEvent::MouseMove, target, canvas->mapToGlobal(target),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &move);
        const auto localPreview = canvas->grab().toImage();
        auto key = [&](QEvent::Type type, int code, Qt::KeyboardModifiers modifiers) {
            QKeyEvent event(type, code, modifiers); QApplication::sendEvent(canvas, &event);
        };
        key(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier);
        const auto throughPreview = canvas->grab().toImage(); QVERIFY(throughPreview != localPreview);
        key(QEvent::KeyPress, Qt::Key_Alt, Qt::ControlModifier | Qt::AltModifier);
        QVERIFY(canvas->grab().toImage() != throughPreview);
        key(QEvent::KeyRelease, Qt::Key_Alt, Qt::ControlModifier);
        QCOMPARE(canvas->grab().toImage(), throughPreview);
        key(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier);
        QCOMPARE(canvas->grab().toImage(), localPreview);
        key(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier);
        key(QEvent::KeyPress, Qt::Key_Alt, Qt::ControlModifier | Qt::AltModifier);
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::ControlModifier | Qt::AltModifier, target);
        QCOMPARE(editor.draft()->regions.size(), 6);
        undo->click(); QCOMPARE(editor.draft()->regions.size(), 2);
        editor.cancelEditing();
    }
    void workspaceToolStripColumns() {
        auto *project = ProjectManager::instance();
        project->createNewProject("Tool columns", 1920, 1080, Qt::black);
        EditorWorkspacePanel workspace; workspace.resize(1000, 720); workspace.show(); QTest::qWait(5);
        auto *strip = workspace.selectionToolStrip(); strip->setColumnCount(1); QTest::qWait(5);
        const auto restore = qScopeGuard([strip] { strip->setColumnCount(1); });
        QVERIFY(!strip->findChild<QWidget *>("SelectionToolResizeGrip"));
        auto *grip = strip;
        const QPoint edge(2, 20);
        const int narrow = strip->width(), viewportWidth = workspace.viewport()->width();
        const QPoint zoomPoint(120, 120);
        QWheelEvent zoom(zoomPoint, workspace.viewport()->mapToGlobal(zoomPoint), QPoint(), QPoint(0, 120),
                         Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(workspace.viewport(), &zoom);
        QVERIFY(workspace.viewport()->getScale() > 1);
        const auto global = grip->mapToGlobal(edge);
        QTest::mouseMove(grip, edge); QCOMPARE(grip->cursor().shape(), Qt::SplitHCursor);
        QTest::mousePress(grip, Qt::LeftButton, Qt::NoModifier, edge);
        auto moveGrip = [&](const QPoint &screen) {
            QMouseEvent move(QEvent::MouseMove, grip->mapFromGlobal(screen), screen,
                             Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(grip, &move); QTest::qWait(5);
        };
        moveGrip(global - QPoint(40, 0));
        QCOMPARE(strip->columnCount(), 2); QVERIFY(strip->width() > narrow);
        QCOMPARE(workspace.viewport()->width(), viewportWidth - (strip->width() - narrow));
        QVERIFY(workspace.viewport()->geometry().right() < strip->geometry().left());
        QCOMPARE(workspace.viewport()->getScale(), 1.0);
        auto *scroll = strip->findChild<QScrollArea *>(); QVERIFY(scroll);
        QCOMPARE(scroll->verticalScrollBar()->maximum(), 0);
        const int withoutScrollbar = strip->width();
        const auto buttons = scroll->widget()->findChildren<QToolButton *>(); QCOMPARE(buttons.size(), 18);
        for (int a = 0; a < buttons.size(); ++a) {
            QVERIFY(scroll->widget()->rect().contains(buttons[a]->geometry()));
            for (int b = a + 1; b < buttons.size(); ++b)
                QVERIFY(!buttons[a]->geometry().intersects(buttons[b]->geometry()));
        }
        QCOMPARE(buttons[0]->y(), buttons[1]->y()); QVERIFY(buttons[0]->x() != buttons[1]->x());
        const int horizontalGap = buttons[1]->x() - (buttons[0]->x() + buttons[0]->width());
        const int verticalGap = buttons[2]->y() - (buttons[0]->y() + buttons[0]->height());
        QCOMPARE(horizontalGap, verticalGap); QCOMPARE(verticalGap, 4);
        const auto right = buttons[1]->mapTo(strip, QPoint(buttons[1]->width(), 0)).x();
        QCOMPARE(strip->width() - right, 4 + scroll->frameWidth());
        QCOMPARE(buttons[16]->y(), buttons[17]->y());
        QCOMPARE(buttons[16]->y() - buttons[14]->geometry().bottom() - 1, verticalGap);
        QVERIFY(workspace.grab().save(QCoreApplication::applicationDirPath() + "/workspace-two-columns.png"));
        { SelectionToolStrip restored; QCOMPARE(restored.columnCount(), 2); }
        moveGrip(global);
        QTest::mouseRelease(grip, Qt::LeftButton, Qt::NoModifier, edge);
        QCOMPARE(strip->columnCount(), 1); QCOMPARE(strip->width(), narrow);
        QCOMPARE(workspace.viewport()->width(), viewportWidth);
        QVERIFY(buttons[0]->y() != buttons[1]->y()); QCOMPARE(buttons[0]->x(), buttons[1]->x());
        QVERIFY(workspace.grab().save(QCoreApplication::applicationDirPath() + "/workspace-one-column.png"));
        strip->setColumnCount(2); workspace.resize(640, 320); QTest::qWait(5);
        QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
        QCOMPARE(strip->width(), withoutScrollbar + scroll->verticalScrollBar()->sizeHint().width());
        for (auto *button : buttons)
            QVERIFY(button->mapTo(scroll->viewport(), QPoint()).x() + button->width() <= scroll->viewport()->width());
        workspace.resize(1000, 720); QTest::qWait(5);
        QCOMPARE(scroll->verticalScrollBar()->maximum(), 0);
        QCOMPARE(strip->width(), withoutScrollbar);
    }
    void staticEditorMaskOrderAndCompactLayout() {
        auto *p = ProjectManager::instance(); p->createNewProject("Mask order", 80, 80, Qt::black);
        QVERIFY(p->addObject("staticgroup") >= 0);
        auto *group = static_cast<StaticGroupObject *>(p->getObjectAt(0).data());
        group->states.clear(); group->maskImages.clear();
        const QList<QColor> colors{Qt::red, Qt::green, Qt::blue, Qt::white};
        for (int i = 0; i < colors.size(); ++i) {
            QImage image(8, 8, QImage::Format_ARGB32); image.fill(Qt::white);
            group->states.append({i * 8, 0, 8, 8, i * 64, colors[i], true}); group->maskImages.append(image);
        }
        StaticImageEditorPanel editor; editor.resize(680, 460); editor.show(); editor.setSelectedObjects({0});
        editor.beginEditing(); QTest::qWait(10);
        auto *canvas = editor.findChild<StaticImageCanvas *>("StaticPartitionCanvas"); QVERIFY(canvas);
        editor.grab().save(QCoreApplication::applicationDirPath() + "/static-editor-compact.png");
        for (auto *button : editor.findChildren<QAbstractButton *>())
            if (button->isVisible()) QVERIFY(editor.rect().contains(button->mapTo(&editor, QPoint()) + button->rect().bottomRight()));
        QTest::mouseDClick(canvas, Qt::LeftButton, Qt::NoModifier, canvas->imageTransform().map(QPointF(4, 4)).toPoint());
        QTest::qWait(190);
        auto *list = editor.findChild<QListWidget *>("StaticMaskList"); QVERIFY(list); QCOMPARE(list->count(), 4);
        list->setCurrentRow(3);
        editor.findChild<QToolButton *>("StaticMaskTop")->click();
        QTRY_COMPARE(editor.draft()->regions[0].masks.first().color, QColor(Qt::white));
        QCOMPARE(list->currentRow(), 0);
        editor.findChild<QToolButton *>("StaticMaskBottom")->click();
        QTRY_COMPARE(editor.draft()->regions[0].masks.last().color, QColor(Qt::white));
        QCOMPARE(list->currentRow(), 3);
        // Preserve relative order when moving a noncontiguous selection to either end.
        list->clearSelection(); list->item(1)->setSelected(true); list->item(3)->setSelected(true);
        editor.findChild<QToolButton *>("StaticMaskTop")->click();
        QTRY_COMPARE(editor.draft()->regions[0].masks[0].color, QColor(Qt::green));
        QCOMPARE(editor.draft()->regions[0].masks[1].color, QColor(Qt::white));
        editor.findChild<QToolButton *>("StaticDraftUndo")->click();
        QCOMPARE(editor.draft()->regions[0].masks[0].color, QColor(Qt::red));
        editor.findChild<QToolButton *>("StaticDraftRedo")->click();
        QCOMPARE(editor.draft()->regions[0].masks[0].color, QColor(Qt::green));
        list->clearSelection();
        list->setCurrentRow(3, QItemSelectionModel::ClearAndSelect);
        QCOMPARE(list->selectedItems().size(), 1);
        QCOMPARE(list->currentItem()->data(Qt::UserRole + 1).value<QColor>(), QColor(Qt::blue));
        QTest::keyClick(list, Qt::Key_Up, Qt::AltModifier | Qt::ShiftModifier);
        QTRY_COMPARE(editor.draft()->regions[0].masks.first().color, QColor(Qt::blue));
        editor.grab().save(QCoreApplication::applicationDirPath() + "/static-editor-compact-masks.png");
        for (auto *button : editor.findChildren<QAbstractButton *>())
            if (button->isVisible()) QVERIFY(editor.rect().contains(button->mapTo(&editor, QPoint()) + button->rect().bottomRight()));
        editor.cancelEditing();
    }
    void staticEditorGesturesAndSelection() {
        auto *p=ProjectManager::instance();QVERIFY(p->createNewProject("Static editor gestures",320,240,Qt::black));QVERIFY(p->addObject("staticgroup")>=0);
        auto source=p->getObjectAt(0);auto *group=static_cast<StaticGroupObject *>(source.data());
        QImage a(16,32,QImage::Format_ARGB32);a.fill(Qt::white);QImage b(16,32,QImage::Format_ARGB32);b.fill(QColor("#00c8f0"));
        group->states={{20,30,16,32,0,Qt::white,true},{36,30,16,32,512,QColor("#00c8f0"),true}};group->maskImages={a,b};
        StaticImageEditorPanel editor;editor.resize(1100,740);editor.show();editor.setSelectedObjects({0});QTest::qWait(5);
        QVERIFY(editor.draft());QVERIFY(!editor.editing());editor.beginEditing();QVERIFY(!source->canResize());
        QVERIFY(!p->isObjectPropertyEditable(source.data(),"Состояние 0: Ширина"));
        auto *canvas=editor.findChild<StaticImageCanvas *>("StaticPartitionCanvas");QVERIFY(canvas);
        auto move=[](QWidget *widget,QPoint point,bool pressed=false){QMouseEvent event(QEvent::MouseMove,QPointF(point),QPointF(widget->mapToGlobal(point)),Qt::NoButton,pressed?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(widget,&event);};
        auto point=[&](double x,double y){return canvas->imageTransform().map(QPointF(x,y)).toPoint();};
        // В маски можно войти до создания разрезов; двойной щелчок не ставит крестик.
        QTest::mouseDClick(canvas,Qt::LeftButton,Qt::NoModifier,point(8,16));QTest::qWait(190);
        auto *part=editor.findChild<StaticImageCanvas *>("StaticMaskCanvas");QVERIFY(part);
        auto *shape=editor.findChild<QToolButton *>("StaticMaskShapeBuilder");QVERIFY(shape);shape->click();
        const auto start=part->imageTransform().map(QPointF(8,16)).toPoint(),end=part->imageTransform().map(QPointF(24,16)).toPoint();
        QTest::mousePress(part,Qt::LeftButton,Qt::NoModifier,start);move(part,end,true);QTest::mouseRelease(part,Qt::LeftButton,Qt::NoModifier,end);
        QCOMPARE(editor.draft()->regions[0].masks.size(),1);QCOMPARE(editor.draft()->regions[0].masks[0].color,QColor("#00c8f0"));
        editor.findChild<QToolButton *>("StaticDraftUndo")->click();QCOMPARE(editor.draft()->regions[0].masks.size(),2);
        editor.findChild<QToolButton *>("StaticDraftRedo")->click();QCOMPARE(editor.draft()->regions[0].masks.size(),1);
        editor.findChild<QToolButton *>("StaticPartBack")->click();QTest::qWait(190);editor.findChild<QToolButton *>("StaticShapeBuilder")->click();
        auto cut=[&](Qt::Orientation orientation,int coordinate,QPointF anchor){
            move(canvas,canvas->imageTransform().map(anchor).toPoint());
            const QPoint position=orientation==Qt::Vertical?QPoint(point(coordinate,0).x(),qRound(canvas->horizontalRulerRect().center().y())):QPoint(qRound(canvas->verticalRulerRect().center().x()),point(0,coordinate).y());
            QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,position);
            const QPoint finish=orientation==Qt::Vertical?point(coordinate,anchor.y()):point(anchor.x(),coordinate);
            move(canvas,finish,true);QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,finish);
        };
        cut(Qt::Vertical,16,{8,16});QCOMPARE(editor.draft()->regions.size(),2);
        cut(Qt::Horizontal,8,{8,16});QCOMPARE(editor.draft()->regions.size(),3);
        // Свободная сторона Т-стыка продолжает линию; следующий щелчок убирает продолжение.
        const auto junction=point(16,8)+QPoint(3,0);move(canvas,junction);
        QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,junction);QCOMPARE(editor.draft()->regions.size(),4);
        move(canvas,junction);QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,junction);QCOMPARE(editor.draft()->regions.size(),3);
        editor.grab().save(QCoreApplication::applicationDirPath()+"/static-editor-partitions.png");
        // Shape builder захватывает несколько прямоугольников одним непрерывным жестом.
        editor.findChild<QToolButton *>("StaticShapeBuilder")->click();
        QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,point(8,4));move(canvas,point(8,20),true);move(canvas,point(24,20),true);
        QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,point(24,20));QCOMPARE(editor.draft()->regions.size(),1);
        editor.findChild<QToolButton *>("StaticShapeBuilder")->click();
        QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,point(8,16));
        QTRY_VERIFY_WITH_TIMEOUT(editor.draft()->regions[0].excluded,QApplication::doubleClickInterval()+250);
        QTest::mouseDClick(canvas,Qt::LeftButton,Qt::NoModifier,point(8,16));QTest::qWait(QApplication::doubleClickInterval()+20);
        QVERIFY(editor.draft()->regions[0].excluded);
        editor.grab().save(QCoreApplication::applicationDirPath()+"/static-editor-masks.png");
        editor.cancelEditing();QVERIFY(source->canResize());QCOMPARE(editor.draft()->regions[0].masks.size(),2);QVERIFY(!source->isStaticImageOptimized());
        editor.beginEditing();
        QVERIFY(p->addObject("speed_scale")>=0);editor.setSelectedObjects({0});QVERIFY(!editor.draft());
        editor.setSelectedObjects({1});QVERIFY(editor.editing());QVERIFY(!source->canResize());editor.cancelEditing();QVERIFY(source->canResize());
    }
    void staticLayerControlsAndHardwareGroups() {
        auto *p = ProjectManager::instance(); p->createNewProject("Layer controls", 80, 80, Qt::black);
        QTemporaryDir temp;
        QImage source(12, 12, QImage::Format_ARGB32); source.fill(Qt::black);
        { QPainter painter(&source); painter.fillRect(2, 2, 8, 8, Qt::green); painter.fillRect(5, 5, 2, 2, Qt::black); }
        const auto file = temp.filePath("regions.png"); QVERIFY(source.save(file)); QVERIFY(p->importImage(file) >= 0);
        ObjectPropertiesPanel properties; properties.resize(290, 650); properties.show(); properties.showObjectProperties(0);
        QTest::qWait(5);
        auto *table = properties.findChild<QTableWidget *>(); QVERIFY(table);
        for (int i = 0; i < table->rowCount(); ++i)
            QVERIFY(!table->item(i, 0)->text().endsWith(": Цвет") && !table->item(i, 0)->text().endsWith(": Порядок"));
        StaticImageEditorPanel editor; editor.resize(1000, 700); editor.show(); editor.setSelectedObjects({0});
        QVERIFY(editor.draft()); QCOMPARE(editor.draft()->regions[0].masks.size(), 3);
        editor.beginEditing(); QVERIFY(editor.editing()); QVERIFY(!p->getObjectAt(0)->canResize());
        auto *canvas = editor.findChild<StaticImageCanvas *>("StaticPartitionCanvas"); QVERIFY(canvas);
        QTest::mouseDClick(canvas, Qt::LeftButton, Qt::NoModifier, canvas->imageTransform().map(QPointF(6, 6)).toPoint()); QTest::qWait(190);
        auto *list = editor.findChild<QListWidget *>("StaticMaskList"); QVERIFY(list); QCOMPARE(list->count(), 3);
        QVERIFY(list->model()->moveRow({}, 2, {}, 0)); QTest::qWait(5);
        QCOMPARE(editor.draft()->regions[0].masks.first().rect, QRect(5, 5, 2, 2));
        editor.findChild<QToolButton *>("StaticDraftUndo")->click();QCOMPARE(editor.draft()->regions[0].masks.first().rect,QRect(0,0,12,12));
        editor.findChild<QToolButton *>("StaticDraftRedo")->click();QCOMPARE(editor.draft()->regions[0].masks.first().rect,QRect(5,5,2,2));
        list->setCurrentRow(0);
        QTimer::singleShot(0, [] {
            auto *dialog = qobject_cast<QColorDialog *>(QApplication::activeModalWidget()); QVERIFY(dialog);
            dialog->setCurrentColor(Qt::blue); dialog->accept();
        });
        editor.findChild<QToolButton *>("StaticMaskColor")->click();
        QCOMPARE(editor.draft()->regions[0].masks.first().color, QColor(Qt::blue));
        editor.grab().save(QCoreApplication::applicationDirPath() + "/static-layer-controls.png");
        QVERIFY(editor.applyEditing()); QVERIFY(p->getObjectAt(0)->isStaticImageOptimized());
        QVERIFY(p->undo()); QVERIFY(p->getObjectAt(0)->canResize()); QVERIFY(p->redo());
        p->createNewProject("Hardware group", 80, 80, Qt::black); QVERIFY(p->addObject("staticgroup") >= 0);
        auto object = p->getObjectAt(0); auto *group = static_cast<StaticGroupObject *>(object.data());
        QImage a(2, 2, QImage::Format_ARGB32); a.fill(Qt::red);
        QImage b(1, 1, QImage::Format_ARGB32); b.fill(Qt::blue);
        group->states = {{0, 0, 2, 2, 0, Qt::red, true}, {0, 0, 1, 1, 4, Qt::blue, true}};
        group->maskImages = {a, b};
        QVERIFY(p->setObjectsProperty({object}, "Состояние 1: Порядок", "1"));
        QCOMPARE(group->states.first().color, QColor(Qt::blue)); QCOMPARE(group->maskImages.first(), b);
        QCOMPARE(group->states[0].addr, 0); QCOMPARE(group->states[1].addr, 1);
        QString error; FpgaSimulator simulator; simulator.loadBundle(FpgaProjectPacketBuilder::buildCurrentProject(&error));
        QCOMPARE(simulator.renderFrame().pixelColor(0, 0), QColor(Qt::blue));
        QVERIFY(p->undo()); group = static_cast<StaticGroupObject *>(p->getObjectAt(0).data());
        QCOMPARE(group->states.first().color, QColor(Qt::red)); QCOMPARE(group->maskImages.first(), a);
    }
    void staticEditorDockFollowsSelection() {
        MainWindow window;window.showNormal();window.resize(1200,800);
        auto *p=ProjectManager::instance();QVERIFY(p->createNewProject("Static editor",640,480,QColor("#17212b")));QVERIFY(p->addObject("staticgroup")>=0);
        auto source=p->getObjectAt(0);auto *group=static_cast<StaticGroupObject *>(source.data());source->setCustomName("Самолёт · статическое изображение");
        QImage mask(180,128,QImage::Format_ARGB32);mask.fill(Qt::transparent);
        QPolygonF plane;for(const auto point:QList<QPointF>{{90,10},{98,55},{160,80},{160,90},{98,80},{98,110},{108,118},{108,122},{90,116},{72,122},{72,118},{82,110},{82,80},{20,90},{20,80},{82,55}})plane.append(point);
        {QPainter painter(&mask);painter.setPen(Qt::NoPen);painter.setBrush(Qt::white);painter.drawPolygon(plane);}
        group->states={{50,50,180,128,0,QColor("#8bdff2"),true}};group->maskImages={mask};
        auto *viewport=window.findChild<ViewportPanel *>();QVERIFY(viewport);
        auto *dock=window.findChild<QDockWidget *>("StaticImageEditorDock");QVERIFY(dock);dock->hide();
        viewport->setSelectedIndexes({0});viewport->selectionChanged({0});QVERIFY(!dock->isVisible());
        dock->show();dock->resize(1120,760);QTest::qWait(10);
        auto *editor=dock->findChild<StaticImageEditorPanel *>();QVERIFY(editor);QVERIFY(editor->draft());QCOMPARE(editor->draft()->size,QSize(180,128));
        editor->beginEditing();QVERIFY(!source->canResize());
        QVERIFY(window.findChild<QLabel *>("StaticOptimizationBadge"));
        auto *canvas=editor->findChild<StaticImageCanvas *>("StaticPartitionCanvas");QVERIFY(canvas);
        const auto transform=canvas->imageTransform();const auto cutX=transform.map(QPointF(64,0)).x();
        QTest::mouseMove(canvas,transform.map(QPointF(40,60)).toPoint());
        QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,QPoint(qRound(cutX),qRound(canvas->horizontalRulerRect().center().y())));
        QTest::mouseMove(canvas,transform.map(QPointF(64,64)).toPoint());QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,transform.map(QPointF(64,64)).toPoint());
        QCOMPARE(editor->draft()->regions.size(),2);
        canvas->setFocus();QTest::keySequence(canvas,QKeySequence::Undo);QTest::qWait(5);
        QCOMPARE(editor->draft()->regions.size(),1);QCOMPARE(p->getObjectCount(),1); // Горячая клавиша действует на черновик, не на сцену.
        QTest::keySequence(canvas,QKeySequence::Redo);QTest::qWait(5);QCOMPARE(editor->draft()->regions.size(),2);
        QTest::mouseMove(canvas,transform.map(QPointF(40,60)).toPoint());
        const auto cutY=transform.map(QPointF(0,40)).y();
        QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,QPoint(qRound(canvas->verticalRulerRect().center().x()),qRound(cutY)));
        QTest::mouseMove(canvas,transform.map(QPointF(40,40)).toPoint());QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,transform.map(QPointF(40,40)).toPoint());
        QCOMPARE(editor->draft()->regions.size(),3);
        editor->findChild<QToolButton *>("StaticExcludeEmpty")->click();
        dock->grab().save(QCoreApplication::applicationDirPath()+"/static-editor-window.png");
        QTest::mouseDClick(canvas,Qt::LeftButton,Qt::NoModifier,canvas->imageTransform().map(QPointF(90,70)).toPoint());QTest::qWait(190);
        dock->grab().save(QCoreApplication::applicationDirPath()+"/static-editor-part.png");
        editor->findChild<QToolButton *>("StaticPartBack")->click();QTest::qWait(190);
        QVERIFY(p->addObject("rectangle")>=0);viewport->setSelectedIndexes({0});viewport->selectionChanged({0});QVERIFY(!editor->draft());
        viewport->setSelectedIndexes({1});viewport->selectionChanged({1});QVERIFY(editor->editing());QCOMPARE(editor->draft()->regions.size(),3);
        QVERIFY(editor->applyEditing());QVERIFY(p->getObjectAt(1)->isStaticImageOptimized());QVERIFY(!p->getObjectAt(1)->canResize());
        auto *properties=window.findChild<ObjectPropertiesPanel *>();QVERIFY(properties);
        auto *table=properties->findChild<QTableWidget *>();QVERIFY(table);
        for(int i=0;i<table->rowCount();++i)QVERIFY(!table->item(i,0)->text().endsWith(": Цвет"));
        QVERIFY(p->undo());QVERIFY(p->getObjectAt(1)->canResize());QVERIFY(!p->getObjectAt(1)->isStaticImageEditing());
        dock->hide();
    }
    void imageKindsAndMasks() {
        auto *p = ProjectManager::instance();
        QTemporaryDir temp;
        QImage image(16, 16, QImage::Format_ARGB32); image.fill(Qt::white);
        const QString png = temp.filePath("mask.png"); QVERIFY(image.save(png));
        const QString svg = temp.filePath("mask.svg");
        QFile source(svg); QVERIFY(source.open(QIODevice::WriteOnly));
        source.write("<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16'><rect width='16' height='16' fill='white'/></svg>"); source.close();
        for (const QString &path : {png, svg}) {
            QVERIFY(p->createNewProject("Images", 640, 480, Qt::black));
            QVERIFY(p->importImage(path, false) >= 0);
            QVERIFY(p->importImage(path, true) >= 0);
            auto *rotating = dynamic_cast<ImageObject *>(p->getObjectAt(0).data());
            auto *fixed = dynamic_cast<ImageObject *>(p->getObjectAt(1).data());
            QVERIFY(rotating && fixed);
            QCOMPARE(rotating->rotationDegrees, 0.0);
            QVERIFY(rotating->supportsRotationHandle()); QVERIFY(!fixed->supportsRotationHandle());
            fixed->setRotation(45); QCOMPARE(fixed->rotationDegrees, 0.0);
            QVERIFY(!fixed->setObjectProperty("Поворот (°)", "45"));
            auto dom = p->buildCompiledFpgaXml();
            QCOMPARE(dom.elementsByTagName("rotationobject").size(), 2); // схема и объект
            QCOMPARE(dom.elementsByTagName("staticgroup").size(), 2);
            const auto mask = dom.documentElement().firstChildElement("objects").firstChildElement("rotationobject").firstChildElement("data").text();
            for (int angle : {0, 90, 180, 270, 360}) {
                rotating->setRotation(angle);
                dom = p->buildCompiledFpgaXml();
                const auto element = dom.documentElement().firstChildElement("objects").firstChildElement("rotationobject");
                QCOMPARE(element.firstChildElement("data").text(), mask);
                const QString hex = element.firstChildElement("init").text();
                QCOMPARE(BitParser::extractSigned(hex, 105, 18), qRound(qSin(qDegreesToRadians(double(angle))) * 65536));
                QCOMPARE(BitParser::extractSigned(hex, 123, 18), qRound(qCos(qDegreesToRadians(double(angle))) * 65536));
            }
            const auto baseline = p->buildCompiledFpgaXml().toByteArray();
            p->groupObjects({0, 1}); p->setGroupViewVisible(p->objectGroups().first().id, false);
            QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), baseline);
            QVERIFY(p->copyObjects({0, 1})); QCOMPARE(p->pasteObjects().size(), 2);
            QVERIFY(dynamic_cast<ImageObject *>(p->getObjectAt(0).data())->isRotationObject());
            QVERIFY(!dynamic_cast<ImageObject *>(p->getObjectAt(1).data())->isRotationObject());
            QVERIFY(p->undo()); QVERIFY(p->redo());
            QVERIFY(p->saveToFile(temp.filePath("images.xml")));
            QVERIFY2(p->loadFromFile(temp.filePath("images.xml")), qPrintable(p->lastErrorMessage()));
            QCOMPARE(p->getObjectCount(), 4);
            QVERIFY(dynamic_cast<ImageObject *>(p->getObjectAt(0).data())->isRotationObject());
            QVERIFY(!dynamic_cast<ImageObject *>(p->getObjectAt(1).data())->isRotationObject());
        }
    }
    void textLayoutAndSymbolPackets() {
        auto doc = textFixture();
        const auto original = doc.toByteArray();
        QString error;
        const auto source = FpgaCompiledDocument::fromDomDocument(doc, &error);
        QVERIFY2(source.isValid(), qPrintable(error));
        TextLayout layout;
        QVERIFY(layoutText("AVA A", source.fonts[0], &layout, &error));
        QCOMPARE(layout.size, QSize(20,4));
        QCOMPARE(layout.glyphs.size(), 4);
        const QList<QPoint> expected = {{0,0},{5,1},{6,0},{14,0}};
        for (int i = 0; i < expected.size(); ++i) QCOMPARE(layout.glyphs[i].position, expected[i]);

        // Тексты одного шрифта разделены другим объектом: порядок слоёв сохраняется.
        auto objects = doc.documentElement().firstChildElement("objects");
        auto rectangle = doc.createElement("rectangle");
        auto init = doc.createElement("init"); init.appendChild(doc.createTextNode(testInit("rectangle", {{"enb",1},{"color",0xabcdef},{"w",1},{"h",1}})));
        rectangle.appendChild(init); objects.appendChild(rectangle);
        auto secondText = objects.firstChildElement("text").cloneNode(true).toElement(); objects.appendChild(secondText);
        const auto bundle = compileTextFixture(doc, &error);
        QVERIFY2(bundle.document.isValid(), qPrintable(error));
        QCOMPARE(bundle.document.objects.size(), 3);
        QCOMPARE(bundle.document.objects[1].type, QString("rectangle"));
        QCOMPARE(bundle.document.memories.size(), 1);
        const QString expectedMask = QStringLiteral("70737076502707717");
        QCOMPARE(bundle.document.memories[0].data, expectedMask);
        QVERIFY(bundle.document.memories[0].kind == FpgaMemoryKind::FontAtlas);
        const auto config = FpgaPipelineConfig::fromScene(bundle.document, &error);
        QVERIFY2(config.isValid(), qPrintable(error));
        QCOMPARE(config.parameterCount(), 11);
        QCOMPARE(config.stages[0].type, 7); QCOMPARE(config.stages[2].type, 7);
        QCOMPARE(config.stages[0].parameterCount, 5); QCOMPARE(config.stages[2].parameterCount, 5);
        QCOMPARE(config.stages[0].ramId, config.stages[2].ramId);
        QCOMPARE(config.systemVerilog().count("TYPE_SYMBOLs"), 3);
        QVERIFY(!bundle.document.schemas.contains("text")); QVERIFY(!bundle.document.schemas.contains("font"));
        int memoryPackets = 0, parameterPackets = 0;
        QByteArray binary;
        for (const auto &packet : bundle.packets) {
            binary += packet.bytes;
            QCOMPARE(quint8(packet.bytes[6]), quint8(packet.type));
            QCOMPARE(packet.bytes.right(4).toHex(), QByteArray::number(FpgaPacketFramer::fletcher32(packet.bytes.left(packet.bytes.size()-4)),16).rightJustified(8,'0'));
            if (packet.type == FpgaPacketType::StaticMemory) {
                ++memoryPackets; QCOMPARE(packet.address,0); QCOMPARE(packet.payloadSize,expectedMask.size());
                QByteArray expected;
                for (const auto level : expectedMask) expected.append(char(level.digitValue()));
                QCOMPARE(packet.bytes.mid(12,expectedMask.size()),expected);
            } else {
                QCOMPARE(packet.type,FpgaPacketType::Parameter);
                QCOMPARE(packet.objId, parameterPackets++);
                QCOMPARE(packet.payloadSize,19);
            }
        }
        QCOMPARE(memoryPackets,1); QCOMPARE(parameterPackets,11);
        for (int i : {0, 2}) {
            const auto &object = bundle.document.objects[i];
            QCOMPARE(object.type,QString("symbols")); QCOMPARE(object.iparams.size(),5);
            const auto hex = object.iparams.first();
            QCOMPARE(BitParser::extract(hex,25,12), quint32(10));
            QCOMPARE(BitParser::extract(hex,37,12), quint32(20));
            QCOMPARE(BitParser::extract(hex,49,12), quint32(3));
            QCOMPARE(BitParser::extract(hex,61,12), quint32(2));
            QCOMPARE(BitParser::extract(hex,73,16), quint32(0));
            QCOMPARE(BitParser::extract(hex,1,24), quint32(0x563412));
            QCOMPARE(hex.left(15), QString(15,'0'));
            QCOMPARE(BitParser::extract(object.iparams[1],73,16), quint32(6));
            QCOMPARE(BitParser::extract(object.iparams[1],25,12), quint32(15));
            QCOMPARE(BitParser::extract(object.iparams[1],37,12), quint32(21));
            QCOMPARE(BitParser::extract(object.iparams[2],73,16), quint32(0));
            QCOMPARE(object.iparams[3],QString(38,'0'));
            QCOMPARE(BitParser::extract(object.iparams[4],25,12), quint32(24));
        }
        QTemporaryDir temp;
        QVERIFY(FpgaPacketDump::writeBinary(temp.filePath("text.bin"),bundle,&error));
        QFile file(temp.filePath("text.bin")); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(),binary);
        QCOMPARE(FpgaUartTransport::sceneBytes(bundle),binary);
        QCOMPARE(textFixture().toByteArray(),original);

        // Симулятор использует реальные байты, а не init/data из сопроводительной модели.
        FpgaSimulator simulator; simulator.loadBundle(bundle); const auto frame = simulator.renderFrame();
        QCOMPARE(frame.pixelColor(10,20), QColor(0x12,0x34,0x56));
        auto withoutMetadata = bundle;
        withoutMetadata.document.memories[0].data.fill('0');
        for (auto &object : withoutMetadata.document.objects) object.iparams.fill(QString(38,'0'));
        simulator.loadBundle(withoutMetadata); QCOMPARE(simulator.renderFrame(),frame);
        withoutMetadata.packets.clear(); simulator.loadBundle(withoutMetadata);
        QVERIFY(simulator.renderFrame() != frame);

        auto otherFont = objects.firstChildElement("font").cloneNode(true).toElement();
        otherFont.setAttribute("index",1); objects.appendChild(otherFont);
        for (auto glyph=otherFont.firstChildElement("init"); !glyph.isNull(); glyph=glyph.nextSiblingElement("init")) {
            auto h=glyph.text(); BitParser::inject(h,137,8,1); glyph.firstChild().setNodeValue(h);
        }
        auto otherText=secondText.cloneNode(true).toElement(); objects.appendChild(otherText);
        auto otherInit=otherText.firstChildElement("init"); auto h=otherInit.text(); BitParser::inject(h,49,8,1); otherInit.firstChild().setNodeValue(h);
        const auto twoFonts=compileTextFixture(doc,&error); QVERIFY2(twoFonts.document.isValid(),qPrintable(error));
        QCOMPARE(twoFonts.document.memories.size(),2);
        QCOMPARE(twoFonts.document.objects.last().memId,1); QCOMPARE(twoFonts.document.objects.first().memId,0);
        int uploads=0; for (const auto &packet:twoFonts.packets) if(packet.type==FpgaPacketType::StaticMemory) ++uploads;
        QCOMPARE(uploads,2);
    }
    void textClippingSpacesAndOffsets() {
        QString error;
        auto doc = textFixture("AA",9,8);
        doc.documentElement().setAttribute("width",11); doc.documentElement().setAttribute("height",10);
        auto objects = doc.documentElement().firstChildElement("objects");
        objects.appendChild(objects.firstChildElement("text").cloneNode(true));
        const auto bundle = compileTextFixture(doc,&error);
        QVERIFY2(bundle.document.isValid(),qPrintable(error));
        QCOMPARE(bundle.document.objects.size(),1);
        const auto &params = bundle.document.objects.first().iparams;
        QCOMPARE(params.size(),4);
        QCOMPARE(bundle.document.memories[0].data, QString("707370765027077177037"));
        for (int i : {0, 2}) {
            const auto hex = params[i];
            QCOMPARE(BitParser::extract(hex,49,12),quint32(2)); QCOMPARE(BitParser::extract(hex,61,12),quint32(2));
            QCOMPARE(BitParser::extract(hex,73,16),quint32(17));
            QCOMPARE(params[i+1],QString(38,'0')); // Вторые A полностью за экраном.
        }
        FpgaSimulator simulator; simulator.loadBundle(bundle); const auto image = simulator.renderFrame();
        QCOMPARE(image.pixelColor(10,9),QColor(0x12,0x34,0x56)); // Вторая строка обрезанного растра.

        auto spaces = compileTextFixture(textFixture("   "),&error);
        QVERIFY2(spaces.document.isValid(),qPrintable(error));
        QCOMPARE(spaces.document.objects.first().iparams,QStringList(3,QString(38,'0')));
        doc = textFixture(QStringLiteral("AЯV"));
        auto init = doc.documentElement().firstChildElement("objects").firstChildElement("text").firstChildElement("init");
        auto hex = init.text(); BitParser::inject(hex,57,16,1); BitParser::inject(hex,73,12,1); BitParser::inject(hex,0,1,0);
        init.firstChild().setNodeValue(hex);
        const auto disabled = compileTextFixture(doc,&error); QVERIFY2(disabled.document.isValid(),qPrintable(error));
        QCOMPARE(disabled.document.objects.size(),1);
        QCOMPARE(BitParser::extract(disabled.document.objects.first().iparams.first(),73,16),quint32(0));
        QCOMPARE(BitParser::extract(disabled.document.objects.first().iparams.first(),0,1),quint32(0));
    }
    void newTextReservesPositionsForUartUpdates() {
        auto *project = ProjectManager::instance();
        project->createNewProject("Text reserve", 640, 160, Qt::black);
        const int index = project->addObject("text");
        auto *text = dynamic_cast<TextObject *>(project->getObjectAt(index).data());
        QVERIFY(text);
        QVERIFY(text->setObjectProperty("Текст", "A"));

        QString error;
        const auto original = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(original.document.isValid(), qPrintable(error));
        QCOMPARE(original.document.textFields.first().capacity, 15);
        QCOMPARE(original.document.objects.first().iparams.size(), 15);
        const auto configuration = FpgaPipelineConfig::fromScene(original.document);

        QTemporaryDir temp;
        const auto path = temp.filePath("text-reserve.xml");
        QVERIFY(project->saveToFile(path));
        QVERIFY2(project->loadFromFile(path), qPrintable(project->lastErrorMessage()));
        text = dynamic_cast<TextObject *>(project->getObjectAt(index).data());
        QVERIFY(text);
        QCOMPARE(text->symbolCapacity, 15);

        for (const auto &value : {QString("AA"), QString(15, 'A'), QString("A"), QString()}) {
            QVERIFY(text->setObjectProperty("Текст", value));
            const auto updated = FpgaProjectPacketBuilder::buildCurrentProject(&error, &original.document);
            QVERIFY2(updated.document.isValid(), qPrintable(error));
            QCOMPARE(FpgaPipelineConfig::fromScene(updated.document), configuration);
            QCOMPARE(updated.document.memories.first().data, original.document.memories.first().data);
            const auto &parameters = updated.document.objects.first().iparams;
            QCOMPARE(parameters.size(), 15);
            for (int i = 0; i < parameters.size(); ++i)
                QCOMPARE(BitParser::extract(parameters[i], 0, 1), quint32(i < value.size()));
        }

        QVERIFY(text->setObjectProperty("Текст", QString(16, 'A')));
        QVERIFY(!FpgaProjectPacketBuilder::buildCurrentProject(&error, &original.document).document.isValid());
        QVERIFY(error.contains("15") && error.contains("16"));

        // Явно выбранный автоматический режим по-прежнему использует длину строки.
        QVERIFY(text->setObjectProperty("Текст", "A"));
        QVERIFY(text->setObjectProperty("Позиции ПЛИС (0 — авто)", "0"));
        QVERIFY(project->saveToFile(path));
        QVERIFY2(project->loadFromFile(path), qPrintable(project->lastErrorMessage()));
        const auto automatic = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(automatic.document.isValid(), qPrintable(error));
        QCOMPARE(automatic.document.textFields.first().capacity, 1);
    }
    void textUartUpdatesKeepAtlasAndPositions() {
        QString error;
        const auto original = compileTextFixture(textFixture(), &error);
        QVERIFY2(original.document.isValid(), qPrintable(error));
        auto compileUpdate = [&](const QString &text) {
            const auto document = FpgaCompiledDocument::fromDomDocument(textFixture(text), &error);
            if (!document.isValid()) return FpgaPacketBundle{};
            const auto scene = FpgaSceneCompiler().compile(document, &error, &original.document);
            return scene.isValid() ? FpgaPacketCompiler().compile(scene, &error) : FpgaPacketBundle{};
        };
        const auto edited = compileUpdate("VA");
        QVERIFY2(edited.document.isValid(), qPrintable(error));
        QCOMPARE(edited.document.memories[0].data, original.document.memories[0].data);
        QCOMPARE(FpgaPipelineConfig::fromScene(edited.document), FpgaPipelineConfig::fromScene(original.document));
        const auto &params = edited.document.objects.first().iparams;
        QCOMPARE(params.size(), 5);
        QCOMPARE(BitParser::extract(params[0],73,16), quint32(6));
        QCOMPARE(BitParser::extract(params[1],25,12), quint32(12));
        for (int i = 2; i < params.size(); ++i) QCOMPARE(params[i], QString(38, '0'));
        const auto empty = compileUpdate("");
        QVERIFY2(empty.document.isValid(), qPrintable(error));
        QCOMPARE(empty.document.objects.first().iparams, QStringList(5, QString(38, '0')));
        QVERIFY(!compileUpdate("AAAAAA").document.isValid());
        QVERIFY(error.contains("5") && error.contains("6"));

#ifdef Q_OS_UNIX
        PtyCapture capture;
        QVERIFY(capture.master >= 0);
        FpgaUartTransport transport;
        QSignalSpy setup(&transport, &FpgaUartTransport::setupComplete);
        FpgaUartConfig config;
        config.portName = QString::fromLocal8Bit(capture.name);
        config.loadBaudRate = 57600;
        QVERIFY(transport.startStreaming(original, config, &error));
        QTRY_COMPARE_WITH_TIMEOUT(setup.size(), 1, 3000);
        const QByteArray initial = QByteArray(1, char(0)) + FpgaUartTransport::sceneBytes(original);
        QTRY_COMPARE_WITH_TIMEOUT(capture.data(), initial, 1000);
        QByteArray delta;
        for (qsizetype i = 0; i < edited.packets.size(); ++i) {
            if (edited.packets[i].bytes != original.packets[i].bytes) {
                QCOMPARE(edited.packets[i].type, FpgaPacketType::Parameter);
                delta += edited.packets[i].bytes;
            }
        }
        QVERIFY(!delta.isEmpty());
        transport.updateScene(edited);
        QTRY_COMPARE_WITH_TIMEOUT(capture.data(), initial + delta, 1000);
#endif
    }
    void textAddressLimitsAndInvalidXml() {
        QString error;
        auto source = FpgaCompiledDocument::fromDomDocument(textFixture("A"),&error);
        const int capacity = FpgaResourceLimits::fontPixels(); // Уже ограничено 16-битным адресом.
        source.fonts[0].maskData = QString(capacity-6,'0') + "707377";
        auto &glyph=source.fonts[0].glyphs['A'];
        glyph.offset = capacity-6;
        const auto scene=FpgaSceneCompiler().compile(source,&error); QVERIFY2(scene.isValid(),qPrintable(error));
        QCOMPARE(scene.memories.first().data.size(),capacity);
        QCOMPARE(BitParser::extract(scene.objects.first().iparams.first(),73,16),quint32(capacity-6));
        const auto full=FpgaPacketCompiler().compile(scene,&error); QVERIFY2(full.document.isValid(),qPrintable(error));
        QCOMPARE(full.packets.last().address,((capacity-1)/1024)*1024);
        QCOMPARE(full.packets.last().payloadSize,((capacity-1)%1024)+1);
        FpgaSimulator simulator; simulator.loadBundle(full); QCOMPARE(simulator.renderFrame().pixelColor(12,21),QColor(0x12,0x34,0x56));
        source.fonts[0].maskData.append('0');
        QVERIFY(!FpgaSceneCompiler().compile(source,&error).isValid()); QVERIFY(error.contains(QString::number(capacity)));
        source = FpgaCompiledDocument::fromDomDocument(textFixture("AAA"),&error);
        source.width = 12000; source.fonts[0].glyphs['A'].advance = 4095;
        QVERIFY(!FpgaSceneCompiler().compile(source,&error).isValid()); QVERIFY(error.contains("12-бит"));
        source = FpgaCompiledDocument::fromDomDocument(textFixture(),&error);
        const auto originalText=source.objects.first();
        for (int i = 0; i < 256; ++i) source.objects.append(originalText);
        QVERIFY(!FpgaSceneCompiler().compile(source,&error).isValid()); QVERIFY(error.contains(QString::number(ApplicationSettings::fpgaParameterArraySize())));
        source.fonts.clear(); source.objects.clear();
        FpgaCompiledObject many; many.type="rectangle"; many.iparams.fill(QString(38,'0'),65537); source.objects.append(many);
        QVERIFY(!FpgaSceneCompiler().compile(source,&error).isValid()); QVERIFY(error.contains("65536"));

        for (int failure = 0; failure < 6; ++failure) {
            auto doc = textFixture();
            auto objects = doc.documentElement().firstChildElement("objects");
            auto font = objects.firstChildElement("font");
            auto glyph = font.firstChildElement("init");
            auto textInit = objects.firstChildElement("text").firstChildElement("init");
            if (failure == 0) font.firstChildElement("data").firstChild().setNodeValue("9");
            if (failure == 1) { auto h=glyph.text(); BitParser::inject(h,101,24,999); glyph.firstChild().setNodeValue(h); }
            if (failure == 2) { auto h=glyph.text(); BitParser::inject(h,125,12,5); glyph.firstChild().setNodeValue(h); }
            if (failure == 3) { auto h=textInit.text(); BitParser::inject(h,49,8,1); textInit.firstChild().setNodeValue(h); }
            if (failure == 4) { auto h=textInit.text(); BitParser::inject(h,73,12,99); textInit.firstChild().setNodeValue(h); }
            if (failure == 5) objects.firstChildElement("text").firstChildElement("data").firstChild().setNodeValue("65536");
            const auto invalid = compileTextFixture(doc,&error);
            QVERIFY(!error.isEmpty()); QVERIFY(!invalid.document.isValid()); QVERIFY(invalid.packets.isEmpty());
        }
        QVERIFY(!compileTextFixture(textFixture("Z"),&error).document.isValid()); QVERIFY(error.contains("U+005A"));
    }
    void textPreviewXmlAndUart() {
        auto *p = ProjectManager::instance(); p->createNewProject("Text",320,160,QColor(20,30,40));
        const int index = p->addObject("text");
        auto *text = dynamic_cast<TextObject *>(p->getObjectAt(index).data()); QVERIFY(text);
        QVERIFY(text->setObjectProperty("Текст",QStringLiteral("A V Я я g y p α ° 1")));
        QVERIFY(text->setObjectProperty("Позиции ПЛИС (0 — авто)","25"));
        text->states[0].x = 5; text->states[0].y = 7;
        QString error;
        const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
        const auto dom = p->buildCompiledFpgaXml();
        QCOMPARE(dom.documentElement().firstChildElement("objects").elementsByTagName("text").size(),1);
        const auto source = FpgaCompiledDocument::fromDomDocument(dom,&error);
        TextLayout layout; QVERIFY(layoutText(text->text,source.fonts.first(),&layout,&error));
        QCOMPARE(text->states.first().w,layout.size.width()); QCOMPARE(text->states.first().h,layout.size.height());
        QImage preview(320,160,QImage::Format_ARGB32); preview.fill(QColor(20,30,40));
        { QPainter painter(&preview); text->draw(painter); }
        FpgaSimulator simulator; simulator.loadBundle(bundle); const auto frame = simulator.renderFrame();
        int maxDifference = 0;
        for (int y=0;y<160;++y) for (int x=0;x<320;++x) {
            const auto a=preview.pixelColor(x,y), b=frame.pixelColor(x,y);
            maxDifference=qMax(maxDifference,qMax(qAbs(a.red()-b.red()),qMax(qAbs(a.green()-b.green()),qAbs(a.blue()-b.blue()))));
        }
        QVERIFY2(maxDifference<=3,qPrintable(QString::number(maxDifference)));
        const auto bytes = FpgaUartTransport::sceneBytes(bundle);
        QTemporaryDir temp; QVERIFY(p->saveToFile(temp.filePath("text.xml"))); QVERIFY2(p->loadFromFile(temp.filePath("text.xml")),qPrintable(p->lastErrorMessage()));
        const auto restored = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(restored.document.isValid(),qPrintable(error));
        QCOMPARE(FpgaUartTransport::sceneBytes(restored),bytes);
        QCOMPARE(restored.document.objects.first().iparams.size(),25);
        // До упаковки в XML координаты и количество символов не должны молча обрезаться.
        text = dynamic_cast<TextObject *>(p->getObjectAt(0).data()); text->states[0].x=-1;
        QVERIFY(!FpgaProjectPacketBuilder::buildCurrentProject(&error).document.isValid()); QVERIFY(!error.isEmpty());
        text->states[0].x=0; text->text=QString(4096,'A');
        QVERIFY(!FpgaProjectPacketBuilder::buildCurrentProject(&error).document.isValid()); QVERIFY(!error.isEmpty());
#ifdef Q_OS_UNIX
        PtyCapture capture; QVERIFY(capture.master>=0);
        FpgaUartTransport sender; FpgaUartConfig config; config.portName=QString::fromLocal8Bit(capture.name);
        config.loadBaudRate=57600; config.baudRate=115200;
        QSignalSpy failed(&sender,&FpgaUartTransport::failed);
        QVERIFY(sender.startStreaming(restored,config,&error));
        const auto expected=QByteArray(1,char(0))+bytes;
        QTRY_VERIFY_WITH_TIMEOUT(capture.data().size()>=expected.size() || !failed.isEmpty(),3000);
        sender.stopStreaming(); QVERIFY(failed.isEmpty()); QCOMPARE(capture.data(),expected);
#endif
    }
    void takeoffProjectTextPreview() {
        const auto path = QFINDTESTDATA("../../tests/Взлет.xml");
        QVERIFY(!path.isEmpty());
        auto *project = ProjectManager::instance();
        QVERIFY2(project->loadFromFile(path), qPrintable(project->lastErrorMessage()));
        QDomDocument xml; QString error;
        QVERIFY2(ProjectXmlFile::read(path, &xml, &error), qPrintable(error));
        const auto source = FpgaCompiledDocument::fromDomDocument(xml, &error);
        QVERIFY2(source.isValid(), qPrintable(error));
        QCOMPARE(source.fonts.size(), 3);
        QSet<int> usedFonts;
        int textCount = 0;
        for (const auto &object : project->getObjects()) {
            auto *text = dynamic_cast<TextObject *>(object.data());
            if (!text) continue;
            ++textCount;
            QVERIFY(text->hasFontAtlas());
            QVERIFY(source.fonts.contains(text->fontIndex));
            const auto &font = source.fonts[text->fontIndex];
            QCOMPARE(text->fontAtlas().maskData, font.maskData);
            QCOMPARE(text->fontAtlas().glyphs.size(), font.glyphs.size());
            usedFonts.insert(text->fontIndex);
            QVERIFY(!text->maskImages.isEmpty());
            const auto state = text->states.first();
            QImage actual(text->maskImages.first().size(), QImage::Format_ARGB32);
            actual.fill(Qt::transparent);
            const auto empty = actual;
            auto expected = actual;
            { QPainter painter(&expected); painter.drawImage(0, 0, text->maskImages.first()); }
            QVERIFY(expected != empty);
            { QPainter painter(&actual); painter.translate(-state.x, -state.y); text->draw(painter); }
            QCOMPARE(actual, expected);
        }
        QCOMPARE(textCount, 32);
        QCOMPARE(usedFonts.size(), 3);
        QImage preview(project->getCanvasWidth(), project->getCanvasHeight(), QImage::Format_ARGB32);
        preview.fill(project->getBackgroundColor());
        { QPainter painter(&preview);
          for (auto it = project->getObjects().crbegin(); it != project->getObjects().crend(); ++it)
              if ((*it)->isViewVisible()) (*it)->draw(painter);
        }
        QVERIFY(preview.save(QCoreApplication::applicationDirPath() + "/takeoff-text-preview.png"));
    }
    void composedTextOverlapAndTrim() {
        QString error;
        auto source=FpgaCompiledDocument::fromDomDocument(textFixture("AA"),&error);
        auto &font=source.fonts[0]; font.glyphs['A'].advance=1;
        auto scene=FpgaSceneCompiler().compile(source,&error); QVERIFY2(scene.isValid(),qPrintable(error));
        QCOMPARE(scene.objects.size(),1); QCOMPARE(scene.objects.first().iparams.size(),2);
        QVERIFY(!scene.warnings.isEmpty());
        TextMask mask; QVERIFY(composeTextMask("AA",font,&mask,&error));
        QCOMPARE(mask.data,QString("77773770")); // Предпросмотр смешивает обе маски.
        font.kerningPairs.insert("AA",-1);
        QVERIFY(composeTextMask("AA",font,&mask,&error));
        QCOMPARE(mask.data,QString("707570")); // 1/2 + 1/2*(1-1/2) = 3/4.
        auto &glyph=font.glyphs['A']; glyph.width=5; glyph.height=4; glyph.advance=5;
        glyph.maskRows="00000\n00700\n00000\n00000";
        QVERIFY(composeTextMask("A",font,&mask,&error));
        QCOMPARE(mask.offset,QPoint(2,1)); QCOMPARE(mask.size,QSize(1,1)); QCOMPARE(mask.data,QString("7"));
    }
    void simulatorPacketValidationAndGroupPriority() {
        QString error;
        auto bundle=compileTextFixture(textFixture("A"),&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
        FpgaSimulator simulator; simulator.loadBundle(bundle); const auto original=simulator.renderFrame();
        for (auto &packet:bundle.packets) if (packet.type==FpgaPacketType::StaticMemory) packet.bytes[12]=char(0);
        simulator.loadBundle(bundle); QVERIFY(!simulator.warnings().isEmpty()); QVERIFY(simulator.renderFrame()!=original);
        bundle=compileTextFixture(textFixture("A"),&error);
        for (auto &packet:bundle.packets) if(packet.type==FpgaPacketType::Parameter) {
            auto payload=packet.bytes.mid(7,packet.bytes.size()-11); payload[2]=0; payload[3]=18;
            packet.bytes=FpgaPacketFramer::frame(quint8(packet.type),payload);
        }
        simulator.loadBundle(bundle); QVERIFY(!simulator.warnings().isEmpty()); QVERIFY(simulator.renderFrame()!=original);
        FpgaHardwareScene scene; scene.width=4; scene.height=4; scene.backgroundColor=QColor(20,30,40);
        scene.schemas.insert("staticgroup",FpgaSchemaRegistry::instance()->buildSchema("staticgroup"));
        FpgaHardwareObject group; group.type="staticgroup"; group.memId=0;
        group.iparams={testInit("staticgroup",{{"enb",1},{"color",0xffffff},{"w",1},{"h",1}}),
                      testInit("staticgroup",{{"enb",1},{"color",0xffffff},{"w",1},{"h",1},{"addr",1}})};
        scene.objects={group}; scene.memories={{FpgaMemoryKind::StaticMask,"07"}};
        bundle=FpgaPacketCompiler().compile(scene,&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
        simulator.loadBundle(bundle); QCOMPARE(simulator.renderFrame().pixelColor(0,0),scene.backgroundColor);
        BitParser::inject(scene.objects[0].iparams[1],25,12,1);
        bundle=FpgaPacketCompiler().compile(scene,&error);
        simulator.loadBundle(bundle); QCOMPARE(simulator.renderFrame().pixelColor(1,0),QColor(Qt::white));
        QCOMPARE(bundle.packets[1].objId,1);
        QCOMPARE(bundle.packets[2].address,0);
        QCOMPARE(bundle.packets[2].bytes.mid(12,2),QByteArray("\0\7",2));
        scene.objects[0].iparams.removeLast(); group.startParamIndex=1; group.iparams.removeFirst(); scene.objects.append(group);
        simulator.loadBundle(FpgaPacketCompiler().compile(scene,&error));
        QCOMPARE(simulator.renderFrame().pixelColor(0,0),QColor(Qt::white)); // Между модулями ноль прозрачен.
    }
    void configurableStaticGroupLimits() {
        QTemporaryDir temp;
        const auto oldPath=qgetenv("AVIONIX_SETTINGS_FILE");
        auto restore=qScopeGuard([&]{qputenv("AVIONIX_SETTINGS_FILE",oldPath);});
        qputenv("AVIONIX_SETTINGS_FILE",temp.filePath("limits.ini").toUtf8());
        auto settings=ApplicationSettings::create();
        QCOMPARE(ApplicationSettings::staticGroupPixels(),65536); QCOMPARE(ApplicationSettings::staticGroupElements(),8);
        settings.setValue("fpga/staticGroupPixels",6); settings.setValue("fpga/staticGroupElements",1); settings.sync();
        QString error;
        auto *project = ProjectManager::instance();
        project->createNewProject("Symbol limits", 80, 50, Qt::black);
        QVERIFY(project->addObject("text") >= 0);
        QVERIFY2(FpgaProjectPacketBuilder::buildCurrentProject(&error).document.isValid(), qPrintable(error));
        auto bundle=compileTextFixture(textFixture("AAAAAAAAA"),&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
        QCOMPARE(bundle.document.objects[0].iparams.size(),9);
        auto scene=bundle.document;
        scene.objects[0].type="staticgroup"; scene.memories[0].kind=FpgaMemoryKind::StaticMask;
        QVERIFY(!FpgaPacketCompiler().compile(scene,&error).document.isValid()); QVERIFY(error.contains("6"));
        scene.memories[0].data="707370";
        QVERIFY(!FpgaPacketCompiler().compile(scene,&error).document.isValid());
        SettingsWindow window;
        auto *pixels=window.findChild<QSpinBox *>("StaticGroupPixelsSpin"); auto *elements=window.findChild<QSpinBox *>("StaticGroupElementsSpin");
        QVERIFY(pixels && elements); window.show(); QTest::qWait(1);
        QCOMPARE(pixels->value(),6); QCOMPARE(elements->value(),1);
        pixels->setValue(65536); elements->setValue(8);
        QVERIFY(QMetaObject::invokeMethod(&window,"saveSettings",Qt::DirectConnection));
        QCOMPARE(ApplicationSettings::staticGroupPixels(),65536); QCOMPARE(ApplicationSettings::staticGroupElements(),8);
    }
    void configurableSymbolLimits() {
        QTemporaryDir temp;
        const auto oldPath=qgetenv("AVIONIX_SETTINGS_FILE");
        auto restore=qScopeGuard([&]{qputenv("AVIONIX_SETTINGS_FILE",oldPath);});
        qputenv("AVIONIX_SETTINGS_FILE",temp.filePath("symbols.ini").toUtf8());
        auto settings=ApplicationSettings::create();
        QCOMPARE(ApplicationSettings::symbolPixels(),65536);
        settings.setValue("fpga/symbolPixels",32768); settings.sync();
        QCOMPARE(ApplicationSettings::symbolPixels(),32768); // Явная ёмкость сохраняется.
        settings.setValue("fpga/symbolPixels",70000); settings.sync();
        QCOMPARE(FpgaResourceLimits::fontPixels(),65536); // Аппаратный адрес имеет 16 бит.
        settings.setValue("fpga/symbolPixels",100000); settings.sync();
        QCOMPARE(FpgaResourceLimits::fontPixels(),65536);
        settings.setValue("fpga/symbolPixels",0); settings.sync();
        QCOMPARE(FpgaResourceLimits::fontPixels(),1);
        settings.setValue("fpga/symbolPixels",17); settings.sync();
        QString error;
        const auto source=FpgaCompiledDocument::fromDomDocument(textFixture("A"),&error);
        const auto scene=FpgaSceneCompiler().compile(source,&error); QVERIFY2(scene.isValid(),qPrintable(error));
        auto bundle=FpgaPacketCompiler().compile(scene,&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
        FpgaSimulator simulator; simulator.loadBundle(bundle); QVERIFY(simulator.warnings().isEmpty());
        settings.setValue("fpga/symbolPixels",16); settings.sync();
        QVERIFY(!FpgaSceneCompiler().compile(source,&error).isValid()); QVERIFY(error.contains("17")); QVERIFY(error.contains("16"));
        QVERIFY(!FpgaPacketCompiler().compile(scene,&error).document.isValid()); QVERIFY(error.contains("16"));
        simulator.loadBundle(bundle); QVERIFY(!simulator.warnings().isEmpty());
        // Обрезанная справа маска также расходует настроенный банк, а не старую константу.
        auto clipped=source; clipped.width=12;
        settings.setValue("fpga/symbolPixels",20); settings.sync();
        QVERIFY(!FpgaSceneCompiler().compile(clipped,&error).isValid()); QVERIFY(error.contains("обрезанными"));
        settings.setValue("fpga/symbolPixels",21); settings.sync();
        const auto clippedScene=FpgaSceneCompiler().compile(clipped,&error); QVERIFY2(clippedScene.isValid(),qPrintable(error));
        QCOMPARE(clippedScene.memories.first().data.size(),21);
        // Лимит SYMBOLs не уменьшает независимый банк STATICGROUP.
        auto staticScene=scene; staticScene.objects[0].type="staticgroup"; staticScene.memories[0].kind=FpgaMemoryKind::StaticMask;
        settings.setValue("fpga/symbolPixels",1); settings.sync();
        QVERIFY2(FpgaPacketCompiler().compile(staticScene,&error).document.isValid(),qPrintable(error));
        SettingsWindow window;
        auto *pixels=window.findChild<QSpinBox *>("SymbolPixelsSpin"); QVERIFY(pixels);
        QCOMPARE(pixels->value(),1); QCOMPARE(pixels->maximum(),65536);
        pixels->setValue(32768);
        QVERIFY(QMetaObject::invokeMethod(&window,"saveSettings",Qt::DirectConnection));
        QCOMPARE(ApplicationSettings::symbolPixels(),32768);
        SettingsWindow reopened;
        QCOMPARE(reopened.findChild<QSpinBox *>("SymbolPixelsSpin")->value(),32768);
        reopened.findChild<QSpinBox *>("SymbolPixelsSpin")->setValue(65536);
        QVERIFY(QMetaObject::invokeMethod(&reopened,"saveSettings",Qt::DirectConnection));
        QCOMPARE(ApplicationSettings::symbolPixels(),65536);
        SettingsWindow largeBank;
        QCOMPARE(largeBank.findChild<QSpinBox *>("SymbolPixelsSpin")->value(),65536);
        QVERIFY(QMetaObject::invokeMethod(&reopened,"resetAllSettings",Qt::DirectConnection));
        QCOMPARE(ApplicationSettings::symbolPixels(),65536);
        QCOMPARE(reopened.findChild<QSpinBox *>("SymbolPixelsSpin")->value(),65536);
    }
    void editorHardwareDataAndExportToggle() {
        auto *p=ProjectManager::instance(); QTemporaryDir temp; QString error;
        p->createNewProject("Toggle",320,160,Qt::black);
        p->addObject("rectangle"); p->addObject("rotationobject"); p->addObject("text");
        QImage pixels(4,3,QImage::Format_ARGB32); pixels.fill(Qt::transparent);
        pixels.setPixelColor(0,0,Qt::red); pixels.setPixelColor(2,2,Qt::green);
        const auto png=temp.filePath("private-source-name.png"); QVERIFY(pixels.save(png)); QVERIFY(p->importImage(png)>=0);
        QVERIFY(p->importImage(png,true)>=0);
        auto *rotating=dynamic_cast<ImageObject *>(p->getObjectAt(0).data()); QVERIFY(rotating); rotating->setRotation(37.125);
        const auto path=temp.filePath("project.xml");
        auto read=[&] { QFile f(path); f.open(QIODevice::ReadOnly); QDomDocument d; d.setContent(f.readAll()); return d; };
        auto check=[&](bool exported) {
            const auto doc=read(); const auto editor=doc.documentElement().firstChildElement("editor");
            QVERIFY(!doc.toString().contains("source-name")); QVERIFY(!doc.toString().contains("private-source-name"));
            for(auto n=editor.firstChildElement("scene").firstChildElement("object");!n.isNull();n=n.nextSiblingElement("object")) {
                QCOMPARE(n.firstChildElement("parameters").isNull(),exported);
                QCOMPARE(n.hasAttribute("hardware-index"),exported);
            }
            if(exported) QVERIFY(editor.firstChildElement("resources").firstChildElement().isNull());
            else QVERIFY(doc.documentElement().firstChildElement("objects").firstChildElement().isNull());
        };
        QVERIFY2(p->saveToFile(path),qPrintable(p->lastErrorMessage())); check(true);
        auto doc=read(); auto init=doc.documentElement().firstChildElement("objects").firstChildElement("rectangle").firstChildElement("init");
        QVERIFY(!init.isNull()); auto hex=init.text(); BitParser::inject(hex,49,12,55); init.firstChild().setNodeValue(hex);
        QFile changed(path); QVERIFY(changed.open(QIODevice::WriteOnly)); auto xml=doc.toString(); xml.replace("windows-1251","UTF-8"); changed.write(xml.toUtf8()); changed.close();
        const auto expectedHardware=FpgaCompiledDocument::fromDomDocument(doc,&error);
        QVERIFY2(p->loadFromFile(path),qPrintable(p->lastErrorMessage()));
        for(const auto &object:p->getObjects()) if(auto *r=dynamic_cast<RectangleObject *>(object.data())) QCOMPARE(r->x,55.0);
        const auto actualHardware=FpgaCompiledDocument::fromDomDocument(p->buildCompiledFpgaXml(),&error);
        QCOMPARE(actualHardware.objects.size(),expectedHardware.objects.size());
        for(int i=0;i<expectedHardware.objects.size();++i) {
            QCOMPARE(actualHardware.objects[i].iparams,expectedHardware.objects[i].iparams);
            QCOMPARE(actualHardware.objects[i].data,expectedHardware.objects[i].data);
        }
        const auto baseline=FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error));
        for(int pass=0;pass<2;++pass) {
            for(int i=0;i<p->getObjectCount();++i) QVERIFY(p->setObjectExportEnabled(i,false));
            QVERIFY2(p->saveToFile(path),qPrintable(p->lastErrorMessage())); check(false);
            QVERIFY2(p->loadFromFile(path),qPrintable(p->lastErrorMessage()));
            for(int i=0;i<p->getObjectCount();++i) QVERIFY(p->setObjectExportEnabled(i,true));
            const auto restored=FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(restored.document.isValid(),qPrintable(error));
            QCOMPARE(FpgaUartTransport::sceneBytes(restored),baseline);
            QVERIFY(p->saveToFile(path)); check(true); QVERIFY(p->loadFromFile(path));
        }
        for(const auto &object:p->getObjects()) if(auto *text=dynamic_cast<TextObject *>(object.data())) {
            QVERIFY(!text->restrictedAtlasEditing); QVERIFY(text->setObjectProperty("Текст","TEST"));
            QVERIFY(text->setObjectProperty("Размер","24")); QVERIFY(text->setObjectProperty("Шрифт","Georgia"));
        }
        QVERIFY2(FpgaProjectPacketBuilder::buildCurrentProject(&error).document.isValid(),qPrintable(error));
    }
    void rectangleCornersAndTransparency() {
        RectangleObject rectangle;
        rectangle.x=50; rectangle.y=50; rectangle.width=80; rectangle.height=60;
        rectangle.fillColor=QColor("#00aaf0"); rectangle.strokeColor=Qt::white; rectangle.strokeWidth=20;
        const auto parameters=rectangle.serializeParams();
        QImage image(180,160,QImage::Format_ARGB32); image.fill(Qt::black);
        { QPainter painter(&image); painter.setRenderHint(QPainter::Antialiasing); rectangle.draw(painter); }
        QCOMPARE(image.pixelColor(31,31),QColor(Qt::white));
        QCOMPARE(image.pixelColor(149,129),QColor(Qt::white));
        QCOMPARE(image.pixelColor(29,29),QColor(Qt::black));
        QCOMPARE(image.pixelColor(51,51),rectangle.fillColor);
        QCOMPARE(rectangle.serializeParams(),parameters);
        image.save(QCoreApplication::applicationDirPath()+"/rectangle-corners.png");
        QVERIFY(rectangle.setObjectProperty("Прозрачность","50"));
        QCOMPARE(rectangle.alpha,128); QCOMPARE(rectangle.serializeParams()["alph"],quint32(3));
        QVERIFY(!rectangle.setObjectProperty("Прозрачность","101")); QCOMPARE(rectangle.alpha,128);
        QVERIFY(rectangle.setObjectProperty("Прозрачность","100"));
        QCOMPARE(rectangle.serializeParams()["enb"],quint32(0));
        RectangleObject restored;
        restored.parse(testInit("rectangle_a",rectangle.serializeParams()),FpgaSchemaRegistry::instance()->buildSchema("rectangle_a"));
        QCOMPARE(restored.alpha,0);
        QVERIFY(restored.setObjectProperty("Прозрачность","0")); QCOMPARE(restored.serializeParams()["enb"],quint32(1));

        auto *p=ProjectManager::instance(); p->createNewProject("Transparency",640,480,Qt::black);
        const int index=p->addObject("rectangle");
        ObjectPropertiesPanel panel; panel.resize(340,540); panel.show(); panel.showObjectProperties(index); QTest::qWait(5);
        auto *spin=panel.findChild<QSpinBox *>("TransparencySpin"); auto *slider=panel.findChild<QSlider *>("TransparencySlider");
        QVERIFY(spin && slider); QCOMPARE(spin->maximum(),100); QCOMPARE(slider->maximum(),100);
        QCOMPARE(spin->value(),0); QCOMPARE(spin->text(),QString("0 %")); QVERIFY(spin->specialValueText().isEmpty());
        auto *layerCombo = panel.findChild<QComboBox *>("ObjectLayerCombo"); QVERIFY(layerCombo);
        QCOMPARE(layerCombo->height(), spin->height());
        EditorWorkspacePanel workspace; workspace.resize(800,500); workspace.show(); QTest::qWait(5);
        auto *workspaceCombo = workspace.findChild<QComboBox *>("WorkspaceLayerCombo"); QVERIFY(workspaceCombo);
        QCOMPARE(workspaceCombo->height(), spin->height());
        workspace.grab().save(QCoreApplication::applicationDirPath()+"/workspace-layer-field.png");
        const auto *properties=panel.findChild<QTableWidget *>("PropertiesTable"); QVERIFY(properties);
        for (int row=0;row<properties->rowCount();++row)
            if (properties->cellWidget(row,1)) QCOMPARE(properties->rowHeight(row),properties->rowHeight(0));
        panel.grab().save(QCoreApplication::applicationDirPath()+"/transparency-controls.png");
        QVERIFY2(spin->parentWidget()->rect().contains(spin->geometry()),qPrintable(QString("editor %1x%2; spin %3,%4 %5x%6; hint %7; minimum %8")
            .arg(spin->parentWidget()->width()).arg(spin->parentWidget()->height()).arg(spin->x()).arg(spin->y()).arg(spin->width()).arg(spin->height()).arg(spin->parentWidget()->sizeHint().height()).arg(spin->minimumSizeHint().height())));
        const auto *lineEdit=spin->findChild<QLineEdit *>(); QVERIFY(lineEdit);
        QVERIFY(spin->rect().contains(QRect(lineEdit->mapTo(spin,QPoint()),lineEdit->size())));
        QVERIFY(slider->width()>=24);
        spin->setValue(50); QCOMPARE(dynamic_cast<RectangleObject *>(p->getObjectAt(index).data())->alpha,128);
        spin->setValue(0);
        slider->sliderPressed(); slider->setValue(25); slider->setValue(50); slider->setValue(75); slider->sliderReleased();
        QCOMPARE(dynamic_cast<RectangleObject *>(p->getObjectAt(index).data())->alpha,64);
        QVERIFY(p->undo()); QCOMPARE(dynamic_cast<RectangleObject *>(p->getObjectAt(index).data())->alpha,255);
        QVERIFY(p->redo());
        panel.showObjectProperties(index); QTest::qWait(5);
        panel.grab().save(QCoreApplication::applicationDirPath()+"/transparency-controls.png");
        const auto bundle=FpgaProjectPacketBuilder::buildCurrentProject(); QVERIFY(bundle.document.isValid());
        FpgaSimulator simulator; simulator.loadBundle(bundle); const auto frame=simulator.renderFrame();
        const auto rect=dynamic_cast<RectangleObject *>(p->getObjectAt(0).data())->getBoundingRect();
        QVERIFY(frame.pixelColor(qRound(rect.center().x()),qRound(rect.center().y()))!=QColor(Qt::black));
    }
    void mergeStaticGroupsAndUndo() {
        auto *p=ProjectManager::instance(); p->createNewProject("Merge",320,160,Qt::black);
        QTemporaryDir temp;
        for (int i=0;i<3;++i) {
            QImage image(16,16,QImage::Format_ARGB32); image.fill(QColor::fromHsv(i*120,255,255));
            const auto path=temp.filePath(QString::number(i)+".png"); QVERIFY(image.save(path)); QVERIFY(p->importImage(path)>=0);
        }
        for (int i=0;i<3;++i) {
            auto *image=dynamic_cast<ImageObject *>(p->getObjectAt(i).data()); image->x=i<2?20:100; image->y=30;
        }
        auto render=[&](){
            QImage frame(320,160,QImage::Format_ARGB32); frame.fill(Qt::black); QPainter painter(&frame);
            for (auto it=p->getObjects().crbegin();it!=p->getObjects().crend();++it) (*it)->draw(painter);
            return frame;
        };
        const auto before=render(); QString error;
        const int mergedIndex=p->mergeStaticGroups({2,0,1,1},&error); QVERIFY2(mergedIndex>=0,qPrintable(error));
        QCOMPARE(p->getObjectCount(),1);
        auto *merged=dynamic_cast<StaticGroupObject *>(p->getObjectAt(0).data()); QVERIFY(merged);
        QCOMPARE(merged->states.size(),3); QCOMPARE(merged->states[1].addr,256); QCOMPARE(merged->states[2].addr,512);
        QCOMPARE(render(),before);
        const auto objects=p->buildCompiledFpgaXml().documentElement().firstChildElement("objects");
        QCOMPARE(objects.elementsByTagName("staticgroup").size(),1); QCOMPARE(objects.elementsByTagName("init").size(),3);
        const auto bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
        QCOMPARE(bundle.document.memories.size(),1); QCOMPARE(bundle.document.memories[0].data.size(),768);
        QVERIFY(p->undo()); QCOMPARE(p->getObjectCount(),3); QVERIFY(dynamic_cast<ImageObject *>(p->getObjectAt(0).data()));
        QVERIFY(p->redo()); QCOMPARE(p->getObjectCount(),1); QCOMPARE(render(),before);
        merged=dynamic_cast<StaticGroupObject *>(p->getObjectAt(0).data());
        QVERIFY(p->setObjectProperty(merged,"Состояние 0: Ширина","20"));
        QCOMPARE(merged->maskImages[0].size(),QSize(20,16)); QCOMPARE(merged->states[1].addr,320);
        QVERIFY(p->undo()); QCOMPARE(render(),before);
        QVERIFY(p->saveToFile(temp.filePath("merged.xml"))); QVERIFY(p->loadFromFile(temp.filePath("merged.xml")));
        merged=dynamic_cast<StaticGroupObject *>(p->getObjectAt(0).data()); QVERIFY(merged); QCOMPARE(merged->states.size(),3);
        QCOMPARE(render(),before);

        p->createNewProject("Eight init",640,480,Qt::black); p->addObject("staticgroup"); p->addObject("staticgroup");
        for (int index=0;index<2;++index) {
            auto *group=dynamic_cast<StaticGroupObject *>(p->getObjectAt(index).data());
            group->states.clear(); group->maskImages.clear();
            for (int i=0;i<4;++i) {
                group->states.append({index*120+i*20,30,16,16,i*256,Qt::white,true});
                QImage mask(16,16,QImage::Format_ARGB32); mask.fill(Qt::white); group->maskImages.append(mask);
            }
        }
        QVERIFY2(p->mergeStaticGroups({0,1},&error)>=0,qPrintable(error));
        merged=dynamic_cast<StaticGroupObject *>(p->getObjectAt(0).data()); QCOMPARE(merged->states.size(),8);
        QVERIFY(p->undo());
        auto *group=dynamic_cast<StaticGroupObject *>(p->getObjectAt(0).data()); group->states.append(group->states.first()); group->maskImages.append(group->maskImages.first());
        const auto original=p->getObjectAt(0);
        QVERIFY(p->mergeStaticGroups({0,1},&error)>=0); QCOMPARE(p->getObjectCount(),1); QVERIFY(!FpgaResourceLimits::inspect(*p->getObjectAt(0)).errors.isEmpty()); QVERIFY(p->undo()); QCOMPARE(p->getObjectCount(),2);
        group->states.resize(1); group->maskImages.resize(1); group->states[0].w=400; group->states[0].h=400;
        QVERIFY(p->mergeStaticGroups({0,1},&error)>=0); QVERIFY(!FpgaResourceLimits::inspect(*p->getObjectAt(0)).errors.isEmpty()); QVERIFY(p->undo()); QCOMPARE(p->getObjectCount(),2);
        group=dynamic_cast<StaticGroupObject *>(p->getObjectAt(0).data());
        group->states[0].w=16; group->states[0].h=16;
        p->addObject("text"); QVERIFY(p->mergeStaticGroups({0,1},&error)<0); QVERIFY(error.contains("текст"));
        p->createNewProject("Full static bank",640,480,Qt::black); p->addObject("staticgroup"); p->addObject("staticgroup");
        for (int i=0;i<2;++i) {
            auto *part=dynamic_cast<StaticGroupObject *>(p->getObjectAt(i).data());
            part->states={{20,20+i*140,256,128,0,Qt::white,true}};
            QImage mask(256,128,QImage::Format_ARGB32); mask.fill(Qt::white); part->maskImages={mask};
        }
        QVERIFY2(p->mergeStaticGroups({0,1},&error)>=0,qPrintable(error));
        merged=dynamic_cast<StaticGroupObject *>(p->getObjectAt(0).data()); QCOMPARE(merged->states[1].addr,32768);
        const auto full=FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(full.document.isValid(),qPrintable(error));
        QCOMPARE(full.document.memories.first().data.size(),65536);
    }
    void rasterMemoryWarnings() {
        auto *p=ProjectManager::instance(); p->createNewProject("Memory",1024,768,Qt::black); const int index=p->addObject("staticgroup");
        auto *group=dynamic_cast<StaticGroupObject *>(p->getObjectAt(index).data());
        group->states[0].w=300; group->states[0].h=300; group->maskImages[0]=QImage(300,300,QImage::Format_ARGB32); group->maskImages[0].fill(Qt::white);
        QVERIFY(!FpgaResourceLimits::inspect(*group).errors.isEmpty());
        ObjectPropertiesPanel panel; panel.resize(360,580); panel.show(); panel.showObjectProperties(index); QTest::qWait(5);
        auto *warning=panel.findChild<QLabel *>("PropertiesHardwareWarning"); QVERIFY(warning); QVERIFY(!warning->isHidden()); QVERIFY(warning->text().contains("90000/65536"));
        panel.grab().save(QCoreApplication::applicationDirPath()+"/memory-warning.png");
        QString error; QVERIFY(!FpgaProjectPacketBuilder::buildCurrentProject(&error).document.isValid()); QVERIFY(error.contains("65536"));
        QTemporaryDir temp; QFile file(temp.filePath("keep.xml")); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("keep"); file.close();
        QVERIFY(!p->saveToFile(file.fileName())); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(),QByteArray("keep")); file.close();
        group->states[0].w=32; group->states[0].h=32; group->changed(); QVERIFY(warning->isHidden());

        p->createNewProject("Rotation memory",1024,768,Qt::black); p->addObject("rotationobject");
        auto *rotation=dynamic_cast<RotationObject *>(p->getObjectAt(0).data()); rotation->maskImage=QImage(300,600,QImage::Format_ARGB32); rotation->maskImage.fill(Qt::white);
        QVERIFY(!FpgaResourceLimits::inspect(*rotation).errors.isEmpty());
        QVERIFY(!FpgaProjectPacketBuilder::buildCurrentProject(&error).document.isValid()); QVERIFY(error.contains("2048"));
        QImage image(20,20,QImage::Format_ARGB32); image.fill(Qt::white); QVERIFY(image.save(temp.filePath("large.png")));
        p->createNewProject("Simplified",1024,768,Qt::black); QVERIFY(p->importImage(temp.filePath("large.png"),true)>=0);
        auto *source=dynamic_cast<ImageObject *>(p->getObjectAt(0).data()); source->width=500; source->height=500;
        const auto report=FpgaResourceLimits::inspect(*source); QVERIFY(report.errors.isEmpty()); QVERIFY(!report.warnings.isEmpty());
        const auto bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(bundle.document.isValid(),qPrintable(error)); QVERIFY(!bundle.warnings.isEmpty());
    }
    void rotatedBoundsAndManipulators() {
        QImage raster(120, 40, QImage::Format_ARGB32); raster.fill(Qt::white);
        ImageObject image(ImageObject::Kind::Rotating); image.setRasterImage(raster, {}); image.x = 100; image.y = 100;
        RotationObject rotation; rotation.xRot = 300; rotation.yRot = 200;
        rotation.left = -60; rotation.right = 60; rotation.top = -20; rotation.bottom = 20;
        for (double angle : {0., 30., 90., 137., 270.}) {
            image.setRotation(angle); rotation.setRotation(angle);
            const double radians = qDegreesToRadians(angle);
            const double width = qAbs(120 * qCos(radians)) + qAbs(40 * qSin(radians));
            const double height = qAbs(120 * qSin(radians)) + qAbs(40 * qCos(radians));
            for (const auto *object : QList<const BaseObject *>{&image, &rotation}) {
                const auto bounds = object->getBoundingRect();
                QVERIFY(qAbs(bounds.width() - width) < .003); QVERIFY(qAbs(bounds.height() - height) < .003);
                const auto polygon = object->selectionPolygon(); QCOMPARE(polygon.size(), 5);
                const auto edge = polygon[1] - polygon[0];
                QVERIFY(qAbs(edge.x() / 120 - qCos(radians)) < .0001);
                QVERIFY(qAbs(edge.y() / 120 - qSin(radians)) < .0001);
                QVERIFY(QLineF(bounds.center(), object->rotationCenter()).length() < .001);
            }
        }
        image.setRotation(90);
        QVERIFY(image.contains(QPointF(160, 65))); // За пределами исходного прямоугольника.
        const auto oldFrame = image.selectionPolygon(); const auto fixedEdge = (oldFrame[0] + oldFrame[3]) / 2;
        image.resizeBy(2, 0, 20, false);
        QCOMPARE(image.width, 140.); QCOMPARE(image.height, 40.);
        const auto newFrame = image.selectionPolygon();
        QVERIFY(QLineF(fixedEdge, (newFrame[0] + newFrame[3]) / 2).length() < .001);

        auto *p = ProjectManager::instance(); QTemporaryDir temp;
        const auto png = temp.filePath("rotated.png"); QVERIFY(raster.save(png));
        for (bool imported : {false, true}) {
            p->createNewProject("Rotated handles", 640, 480, Qt::black);
            if (imported) QVERIFY(p->importImage(png, true) >= 0); else QVERIFY(p->addObject("rotationobject") >= 0);
            const auto object = p->getObjectAt(0);
            if (auto *v = dynamic_cast<ImageObject *>(object.data())) { v->x = 240; v->y = 180; v->width = 120; v->height = 40; }
            else { auto *raw = static_cast<RotationObject *>(object.data()); raw->xRot = 300; raw->yRot = 200; raw->left = -60; raw->right = 60; raw->top = -20; raw->bottom = 20; }
            object->setRotation(45); p->setSnapToCanvas(false); p->setSnapToGrid(false); p->setSnapToObjects(false);
            ViewportPanel viewport; viewport.resize(640, 480); viewport.show(); viewport.setSelectedIndex(0); QTest::qWait(5);
            auto point = [](QPointF position) { return QPoint(qRound(16 + position.x() * .95), qRound(12 + position.y() * .95)); };
            const auto polygon = object->selectionPolygon();
            const auto middle = (polygon[1] + polygon[2]) / 2;
            const auto direction = (polygon[1] - polygon[0]) / QLineF(polygon[0], polygon[1]).length();
            const auto to = point(middle + direction * 25);
            QTest::mousePress(&viewport, Qt::LeftButton, Qt::NoModifier, point(middle));
            QMouseEvent move(QEvent::MouseMove, QPointF(to), QPointF(viewport.mapToGlobal(to)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&viewport, &move); QTest::mouseRelease(&viewport, Qt::LeftButton, Qt::NoModifier, to);
            QVERIFY(QLineF(object->selectionPolygon()[0], object->selectionPolygon()[1]).length() > 140);
            if (imported) viewport.grab().save(QCoreApplication::applicationDirPath() + "/rotated-selection.png");
            QVERIFY(p->undo());
            QVERIFY(qAbs(QLineF(p->getObjectAt(0)->selectionPolygon()[0], p->getObjectAt(0)->selectionPolygon()[1]).length() - 120) < .001);
        }
    }
    void persistentObjectNames() {
        auto *p = ProjectManager::instance(); p->createNewProject("Names", 640, 480, Qt::black);
        QVERIFY(p->addObject("rectangle") >= 0); const auto a = p->getObjectAt(0);
        QVERIFY(p->addObject("rectangle") >= 0); const auto b = p->getObjectAt(0);
        const auto aName = a->customName(), bName = b->customName();
        QVERIFY(aName.startsWith("1. ")); QVERIFY(bName.startsWith("2. "));
        QVERIFY(p->reorderObjects({1, 0})); QCOMPARE(a->customName(), aName); QCOMPARE(b->customName(), bName);
        QVERIFY(p->renameObject(0, "Только имя"));
        ObjectListPanel list; list.refreshList(); bool found = false;
        for (auto *label : list.findChildren<QLabel *>("ObjectListRowLabel")) found |= label->text() == "Только имя";
        QVERIFY(found);
        QVERIFY(p->renameObject(0, "")); list.refreshList(); found = false;
        for (auto *label : list.findChildren<QLabel *>("ObjectListRowLabel")) found |= label->text() == a->getDisplayName();
        QVERIFY(found); // Автоматический номер не возвращается после его удаления.
        QVERIFY(p->renameObject(0, "Только имя"));
        QVERIFY(p->addObject("rectangle") >= 0); QVERIFY(p->getObjectAt(0)->customName().startsWith("3. "));
        QVERIFY(p->removeObjects({0}));
        QTemporaryDir temp; const auto file = temp.filePath("names.xml");
        QVERIFY(p->saveToFile(file)); QVERIFY(p->loadFromFile(file));
        QCOMPARE(p->getObjectAt(0)->customName(), QString("Только имя"));
        QVERIFY(p->addObject("rectangle") >= 0); const auto name = p->getObjectAt(0)->customName(); QVERIFY(name.startsWith("4. "));
        QVERIFY(p->undo()); QVERIFY(p->redo()); QCOMPARE(p->getObjectAt(0)->customName(), name);
        QVERIFY(p->copyObjects({0})); QCOMPARE(p->pasteObjects().size(), 1); QVERIFY(p->getObjectAt(0)->customName().startsWith("5. "));
        const int layer = p->duplicateEditorLayer(p->activeLayerId()); QVERIFY(layer > 1);
        QSet<QString> names;
        for (const auto &object : p->getObjects()) { QVERIFY(!names.contains(object->customName())); names.insert(object->customName()); }
        QVERIFY(p->saveToFile(file));
        QDomDocument old; QString error; QVERIFY(ProjectXmlFile::read(file, &old, &error));
        const auto editor = old.documentElement().firstChildElement("editor");
        editor.firstChildElement("workspace").removeAttribute("next-object-number");
        editor.firstChildElement("scene").firstChildElement("object").firstChildElement("name").firstChild().setNodeValue("");
        QDomDocument legacy; legacy.appendChild(legacy.importNode(old.documentElement(), true));
        QVERIFY(ProjectXmlFile::write(file, legacy, &error)); QVERIFY2(p->loadFromFile(file), qPrintable(p->lastErrorMessage()));
        const auto migrated = p->getObjectAt(0); QVERIFY(migrated->customName().startsWith("1. "));
        const auto migratedName = migrated->customName(); QVERIFY(p->sendObjectsToBack({0})); QCOMPARE(migrated->customName(), migratedName);
    }
    void altDragDuplication() {
        auto *p = ProjectManager::instance(); p->createNewProject("Alt drag", 640, 480, Qt::black); QVERIFY(p->addObject("rectangle") >= 0);
        auto source = p->getObjectAt(0); auto *r = static_cast<RectangleObject *>(source.data());
        r->x = 60; r->y = 70; r->width = 80; r->height = 40; r->strokeColor = Qt::transparent;
        p->setSnapToCanvas(false); p->setSnapToGrid(false); p->setSnapToObjects(false); QVERIFY(p->copyObjects({0}));
        ViewportPanel viewport; viewport.resize(640, 480); viewport.show(); viewport.setSelectedIndex(0); QTest::qWait(5);
        auto point = [](double x, double y) { return QPoint(qRound(16 + x * .95), qRound(12 + y * .95)); };
        auto move = [&](QPoint position, Qt::KeyboardModifiers modifiers) {
            QMouseEvent event(QEvent::MouseMove, QPointF(position), QPointF(viewport.mapToGlobal(position)), Qt::NoButton, Qt::LeftButton, modifiers);
            QApplication::sendEvent(&viewport, &event);
        };
        QTest::mousePress(&viewport, Qt::LeftButton, Qt::AltModifier, point(100, 90));
        move(point(101, 90), Qt::AltModifier); QCOMPARE(p->getObjectCount(), 1);
        QTest::mouseRelease(&viewport, Qt::LeftButton, Qt::AltModifier, point(101, 90)); QCOMPARE(r->x, 60.);
        QTest::mousePress(&viewport, Qt::LeftButton, Qt::AltModifier, point(100, 90));
        move(point(140, 120), Qt::AltModifier); QCOMPARE(p->getObjectCount(), 2);
        QCOMPARE(r->x, 60.); QCOMPARE(r->y, 70.);
        auto *copy = static_cast<RectangleObject *>(p->getObjectAt(0).data()); QVERIFY(copy != r);
        QVERIFY(qAbs(copy->x - 100) < 1.5); QVERIFY(qAbs(copy->y - 100) < 1.5);
        QVERIFY(copy->customName().startsWith("2. ")); QCOMPARE(viewport.getSelectedIndexes(), QList<int>{0});
        move(point(160, 130), Qt::AltModifier); move(point(180, 140), Qt::NoModifier); QCOMPARE(p->getObjectCount(), 2);
        QTest::mouseRelease(&viewport, Qt::LeftButton, Qt::NoModifier, point(180, 140));
        const auto copyBounds = copy->getBoundingRect();
        QVERIFY(p->undo()); QCOMPARE(p->getObjectCount(), 1); QCOMPARE(p->getObjectAt(0)->getBoundingRect().topLeft(), QPointF(60, 70));
        QVERIFY(p->redo()); QCOMPARE(p->getObjectCount(), 2); QCOMPARE(p->getObjectAt(0)->getBoundingRect(), copyBounds);
        QVERIFY(p->undo()); viewport.setSelectedIndex(0);
        QTest::mousePress(&viewport, Qt::LeftButton, Qt::AltModifier, point(100, 90));
        move(point(140, 120), Qt::AltModifier); QCOMPARE(p->getObjectCount(), 2);
        QTest::keyClick(&viewport, Qt::Key_Escape); QCOMPARE(p->getObjectCount(), 1); QVERIFY(!p->canRedo());
        QTest::mouseRelease(&viewport, Qt::LeftButton, Qt::NoModifier, point(140, 120));
        QCOMPARE(p->pasteObjects().size(), 1); QCOMPARE(static_cast<RectangleObject *>(p->getObjectAt(0).data())->x, 84.);
        // Копирование группы сохраняет внутренние связи и исходные редакторские слои.
        QVERIFY(p->groupObjects({0, 1}) >= 0); const int originalLayer = p->getObjectAt(0)->editorLayerId();
        p->addEditorLayer(); p->setShowAllLayers(true);
        const auto copies = p->duplicateObjects({0, 1}); QCOMPARE(copies, (QList<int>{0, 1}));
        QCOMPARE(p->objectGroups().size(), 2); QCOMPARE(p->groupMembersForObject(0), copies);
        QCOMPARE(p->getObjectAt(0)->editorLayerId(), originalLayer);
        QVERIFY(p->setObjectSelectionLocked(0, true)); const int count = p->getObjectCount(); QVERIFY(p->duplicateObjects({0}).isEmpty()); QCOMPARE(p->getObjectCount(), count);
        SettingsWindow settings; bool shortcut = false;
        for (const auto *label : settings.findChildren<QLabel *>()) shortcut |= label->text().contains("Alt/Option + перетаскивание");
        QVERIFY(shortcut);
    }
    void transformModifiersAndMenus() {
        auto *p=ProjectManager::instance(); p->createNewProject("Modifiers",640,480,Qt::black); p->addObject("rectangle");
        p->setSnapToCanvas(false); p->setSnapToGrid(false); p->setSnapToObjects(false);
        auto *rectangle=dynamic_cast<RectangleObject *>(p->getObjectAt(0).data()); rectangle->x=60; rectangle->y=70; rectangle->width=100; rectangle->height=50;
        ViewportPanel viewport; viewport.resize(640,480); viewport.show(); viewport.setSelectedIndex(0); QTest::qWait(5);
        auto point=[](double x,double y){return QPoint(qRound(16+x*.95),qRound(12+y*.95));};
        auto move=[&](QPoint position,Qt::KeyboardModifiers modifiers){
            QMouseEvent event(QEvent::MouseMove,QPointF(position),QPointF(viewport.mapToGlobal(position)),Qt::NoButton,Qt::LeftButton,modifiers);
            QApplication::sendEvent(&viewport,&event);
        };
        QTest::mousePress(&viewport,Qt::LeftButton,Qt::ShiftModifier,point(160,120));
        move(point(240,130),Qt::ShiftModifier); QTest::mouseRelease(&viewport,Qt::LeftButton,Qt::ShiftModifier,point(240,130));
        QVERIFY(qAbs(rectangle->width/rectangle->height-2)<.001); QVERIFY(rectangle->width>150); QCOMPARE(viewport.getSelectedIndexes(),QList<int>{0});
        QVERIFY(p->undo()); rectangle=dynamic_cast<RectangleObject *>(p->getObjectAt(0).data()); QCOMPARE(rectangle->width,100.); QCOMPARE(rectangle->height,50.);
        QTemporaryDir temp; QImage raster(16,16,QImage::Format_ARGB32); raster.fill(Qt::white); QVERIFY(raster.save(temp.filePath("rotate.png")));
        QVERIFY(p->importImage(temp.filePath("rotate.png"),true)>=0);
        auto *image=dynamic_cast<ImageObject *>(p->getObjectAt(0).data()); image->x=200; image->y=150; image->width=100; image->height=50;
        viewport.setSelectedIndex(0);
        for (const auto modifier : {Qt::ShiftModifier,Qt::ControlModifier}) {
            const auto polygon = image->selectionPolygon();
            const auto edge = polygon[1] - polygon[0];
            const auto handle = (polygon[0] + polygon[1]) / 2 + QPointF(edge.y(), -edge.x()) * (24 / .95 / QLineF(polygon[0], polygon[1]).length());
            QTest::mousePress(&viewport,Qt::LeftButton,modifier,point(handle.x(),handle.y()));
            move(point(300,120),modifier); QTest::mouseRelease(&viewport,Qt::LeftButton,modifier,point(300,120));
            const double step=modifier==Qt::ShiftModifier?15.:90.;
            QVERIFY(qAbs(image->rotationDegrees/step-qRound(image->rotationDegrees/step))<.001);
            QCOMPARE(image->x,200.); QCOMPARE(image->y,150.);
        }
        MainWindow window;
        auto *merge=window.findChild<QAction *>("MergeStaticAction"); QVERIFY(merge); QCOMPARE(merge->shortcut(),QKeySequence("Ctrl+Alt+G"));
        QVERIFY(window.findChild<QAction *>("ProportionalResizeAction")); QVERIFY(window.findChild<QAction *>("SteppedRotationAction"));
        QVERIFY(window.findChild<QToolButton *>("MergeStaticButton"));
        SettingsWindow settings; int shortcuts=0;
        for(auto *label:settings.findChildren<QLabel *>()) if(label->text()==QKeySequence("Ctrl+Alt+G").toString(QKeySequence::NativeText) || label->text()==QKeySequence("Ctrl+Alt+M").toString(QKeySequence::NativeText) || label->text()==QKeySequence("Ctrl+Shift+P").toString(QKeySequence::NativeText) || label->text()==QKeySequence("Ctrl+Shift+R").toString(QKeySequence::NativeText)) ++shortcuts;
        QCOMPARE(shortcuts,4);
    }
    void selectionAndLocks() {
        auto *p = ProjectManager::instance();
        p->createNewProject("Selection", 640, 480, Qt::black);
        p->addObject("aviahorizont"); p->addObject("rectangle"); p->addObject("rectangle");
        auto *a = dynamic_cast<RectangleObject *>(p->getObjectAt(0).data());
        auto *b = dynamic_cast<RectangleObject *>(p->getObjectAt(1).data());
        a->x = 60; a->y = 70; a->width = 80; a->height = 60;
        b->x = 280; b->y = 70; b->width = 80; b->height = 60;
        ViewportPanel viewport; viewport.resize(640,480); viewport.show(); QTest::qWait(5);
        auto point = [](double x, double y) { return QPoint(qRound(16 + x * 0.95), qRound(12 + y * 0.95)); };
        QObject::connect(&viewport, &ViewportPanel::selectionChanged, &viewport, &ViewportPanel::setSelectedIndexes);
        QTest::mouseClick(&viewport, Qt::LeftButton, Qt::NoModifier, point(100,100));
        QCOMPARE(viewport.getSelectedIndexes(), QList<int>{0});
        QTest::mouseClick(&viewport, Qt::LeftButton, Qt::ShiftModifier, point(320,100));
        QCOMPARE(viewport.getSelectedIndexes(), (QList<int>{0,1}));
        QTest::mouseClick(&viewport, Qt::LeftButton, Qt::ControlModifier, point(100,100));
        QCOMPARE(viewport.getSelectedIndexes(), QList<int>{1});
        QVERIFY(p->setObjectSelectionLocked(1, true)); QVERIFY(viewport.getSelectedIndexes().isEmpty());
        QVERIFY(p->setObjectSelectionLocked(2, true)); // Фон нельзя захватить рамкой.
        QTest::mousePress(&viewport, Qt::LeftButton, Qt::NoModifier, point(30,30));
        QTest::mouseMove(&viewport, point(400,200));
        QTest::mouseRelease(&viewport, Qt::LeftButton, Qt::NoModifier, point(400,200));
        QCOMPARE(viewport.getSelectedIndexes(), QList<int>{0});
        const int group = p->groupObjects({0,1}); QVERIFY(group >= 0);
        viewport.setSelectedIndexes({});
        QTest::mouseClick(&viewport, Qt::LeftButton, Qt::NoModifier, point(100,100));
        QCOMPARE(viewport.getSelectedIndexes(), QList<int>{0}); // Замок члена группы учитывается.
        ObjectListPanel list; list.refreshList(); list.show(); QTest::qWait(1);
        int locks = 0;
        for (auto *button : list.findChildren<QToolButton *>()) if (button->property("selectionLock").toBool()) ++locks;
        QCOMPARE(locks, 4); // Три объекта и группа.
        QVERIFY(p->setGroupSelectionLocked(group, true)); QVERIFY(viewport.getSelectedIndexes().isEmpty());
        QVERIFY(p->undo()); QVERIFY(!p->getObjectAt(0)->isSelectionLocked()); QVERIFY(p->getObjectAt(1)->isSelectionLocked());
        QVERIFY(p->redo()); QVERIFY(p->getObjectAt(0)->isSelectionLocked());
        list.refreshList(); list.selectRows({0,1,2});
        QVERIFY(list.findChild<QListWidget *>()->selectedItems().isEmpty());
        auto *widget = list.findChild<QListWidget *>();
        for (auto *button : widget->itemWidget(widget->item(0))->findChildren<QToolButton *>()) {
            if (button->property("selectionLock").toBool()) { button->click(); break; }
        }
        QVERIFY(!p->getObjectAt(0)->isSelectionLocked()); QVERIFY(!p->getObjectAt(1)->isSelectionLocked());
    }
    void toolbarAndRussianDialogs() {
        EditorWorkspacePanel workspace; workspace.resize(760, 360); workspace.show(); QTest::qWait(5);
        auto *strip = workspace.selectionToolStrip();
        auto *mergeButton = strip->findChild<QToolButton *>("MergeStaticButton"); QVERIFY(mergeButton);
        auto *neighbor = strip->findChild<QToolButton *>("SelectionToolButton"); QVERIFY(neighbor);
        QCOMPARE(mergeButton->size(),neighbor->size());
        QCOMPARE(mergeButton->iconSize(),neighbor->iconSize());
        QCOMPARE(strip->geometry().bottom(), workspace.viewport()->geometry().bottom());
        QCOMPARE(strip->height(), workspace.viewport()->height());
        auto *scroll = strip->findChild<QScrollArea *>(); QVERIFY(scroll);
        QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
        workspace.resize(760, 1400); QTest::qWait(5);
        QCOMPARE(strip->height(), workspace.viewport()->height());
        QCOMPARE(scroll->verticalScrollBar()->maximum(), 0);
        QColorDialog color; color.setOption(QColorDialog::DontUseNativeDialog); color.show(); QTest::qWait(5);
        bool russian = false;
        for (auto *label : color.findChildren<QLabel *>()) {
            russian = russian || label->text().contains(QStringLiteral("цвет"), Qt::CaseInsensitive);
            QVERIFY(!label->text().contains("Basic colors"));
        }
        QVERIFY(russian);
        color.grab().save(QCoreApplication::applicationDirPath()+"/russian-colors.png");
        MainWindow window;
        auto menus = window.menuBar()->findChildren<QMenu *>(QString(), Qt::FindDirectChildrenOnly);
        int imports = 0;
        for (auto *menu : menus) for (auto *action : menu->actions()) {
            if (action->text().startsWith(QStringLiteral("Добавить "))
                && action->text().contains(QStringLiteral("изображение"))) {
                QCOMPARE(menu->title(), QStringLiteral("Объекты")); ++imports;
            }
        }
        QCOMPARE(imports, 2);
    }
    void globalCommandShortcuts() {
        auto *p=ProjectManager::instance(); p->createNewProject("shortcuts",1024,768,Qt::black); p->addObject("rectangle");
        ApplicationSettings::create().setValue("autoLoad",false);
        MainWindow window; window.showNormal(); window.resize(1100,720);
        window.activateWindow(); QTest::qWait(10);
        auto *panel=window.findChild<FpgaStreamingPanel *>(); QVERIFY(panel);
        auto buttonFor=[panel](const QKeySequence &key) -> QToolButton * {
            const auto suffix=QStringLiteral("(%1)").arg(key.toString(QKeySequence::NativeText));
            for(auto *button:panel->findChildren<QToolButton *>())
                if(button->toolTip().endsWith(suffix)) return button;
            return nullptr;
        };
        for(auto *scope:QList<QWidget *>{panel,window.findChild<ViewportSettingsPanel *>(),window.findChild<AircraftPositionPanel *>(),
                                       window.findChild<LayersPanel *>(),window.findChild<ObjectListPanel *>()}) {
            QVERIFY(scope);
            for(auto *button:scope->findChildren<QToolButton *>()) {
                QVERIFY2(button->actions().isEmpty(),qPrintable("Unexpected button menu: "+button->toolTip()));
                QVERIFY(!button->menu());
            }
        }
        for(const auto *key:{"Ctrl+Alt+B","Ctrl+Alt+F","Ctrl+Alt+U"}) {
            auto *button=buttonFor(QKeySequence(key)); QVERIFY(button);
            const bool before=button->isChecked();
            QTest::keySequence(&window,QKeySequence(key)); QCOMPARE(button->isChecked(),!before);
            QTest::keySequence(&window,QKeySequence(key)); QCOMPARE(button->isChecked(),before);
        }
        auto *dock=window.findChild<QDockWidget *>("FpgaStreamingDock"); QVERIFY(dock);
        dock->setFloating(true); dock->show(); dock->activateWindow(); QTest::qWait(5);
        auto *uart=buttonFor(QKeySequence("Ctrl+Alt+U")); QVERIFY(uart);
        QTest::keySequence(panel,QKeySequence("Ctrl+Alt+U")); QVERIFY(uart->isChecked());
        QTest::keySequence(panel,QKeySequence("Ctrl+Alt+U")); QVERIFY(!uart->isChecked());
        dock->hide(); window.activateWindow(); QTest::qWait(5);
        QSignalSpy launched(panel,&FpgaStreamingPanel::simulatorLaunchRequested);
        auto *stop=buttonFor(QKeySequence("Ctrl+Shift+Return")); QVERIFY(stop);
        QTest::keySequence(&window,QKeySequence("Ctrl+Return")); QCOMPARE(launched.size(),1); QVERIFY(stop->isEnabled());
        window.activateWindow(); QTest::qWait(5);
        QTest::keySequence(&window,QKeySequence("Ctrl+Return")); QCOMPARE(launched.size(),1);
        QTest::keySequence(&window,QKeySequence("Ctrl+Shift+Return")); QVERIFY(!stop->isEnabled());
        QTest::keySequence(&window,QKeySequence("Ctrl+Enter")); QCOMPARE(launched.size(),2);
        window.activateWindow(); QTest::qWait(5);
        QTest::keySequence(&window,QKeySequence("Ctrl+Shift+Enter")); QVERIFY(!stop->isEnabled());
        p->addObject("layer3d");
        auto *autopilot=window.findChild<QToolButton *>("AircraftAutopilotButton"); QVERIFY(autopilot && autopilot->isEnabled());
        QTest::keySequence(&window,QKeySequence("Ctrl+Alt+A")); QVERIFY(autopilot->isChecked());
        QTest::keySequence(&window,QKeySequence("Ctrl+Alt+A")); QVERIFY(!autopilot->isChecked());
        auto *exportAction=window.findChild<QAction *>("ExportFpgaConfigurationAction"); QVERIFY(exportAction);
        QVERIFY(panel->actions().contains(exportAction)); QCOMPARE(exportAction->shortcut(),QKeySequence("Ctrl+Alt+E"));
        QTemporaryDir temp; const auto path=temp.filePath("tube_config_pkg.sv"); bool inspected=false,browsed=false;
        QTimer::singleShot(0,&window,[&] {
            if(auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                inspected=dialog->objectName()=="FpgaConfigurationDialog";
                dialog->activateWindow(); QTest::qWait(5);
                QTimer::singleShot(150,dialog,[&] {
                    if(auto *picker=qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) { browsed=true; picker->reject(); }
                });
                QTest::keySequence(dialog,QKeySequence("Alt+O"));
                QTest::qWait(200);
                if(auto *field=dialog->findChild<QLineEdit *>("FpgaConfigurationPathEdit")) field->setText(path);
                dialog->accept();
            }
        });
        QTest::keySequence(&window,QKeySequence("Ctrl+Alt+E")); QVERIFY(inspected && browsed); QVERIFY(QFileInfo::exists(path));
        SettingsWindow settings;
        auto *hotkeys=settings.findChild<QScrollArea *>("HotkeysScrollArea"); QVERIFY(hotkeys);
        QSet<QString> documented;
        for(auto *label:hotkeys->widget()->findChildren<QLabel *>()) documented.insert(QKeySequence(label->text()).toString(QKeySequence::PortableText));
        QMap<QString,QAction *> registered;
        for(auto *action:window.findChildren<QAction *>()) {
            QVERIFY(!action->text().endsWith("…") && !action->text().endsWith("..."));
            if(action->shortcut().isEmpty()) continue;
            for(const auto &key:action->shortcuts()) {
                const auto text=key.toString(QKeySequence::PortableText);
                QVERIFY2(documented.contains(text),qPrintable("Shortcut missing from Settings: "+action->text()+" / "+text));
                if(action->shortcutContext()!=Qt::WindowShortcut) continue;
                QVERIFY2(!registered.contains(text) || registered.value(text)==action,qPrintable("Duplicate global shortcut: "+text));
                registered.insert(text,action);
            }
        }
        NewProjectDialog newProject;
        for(auto *dialog:QList<QWidget *>{&settings,&newProject}) for(auto *button:dialog->findChildren<QAbstractButton *>()) {
            if(button->shortcut().isEmpty()) continue;
            const auto key=button->shortcut().toString(QKeySequence::PortableText);
            QVERIFY2(documented.contains(key),qPrintable("Dialog shortcut missing from Settings: "+button->text()+" / "+key));
        }
        QStringList gestureTexts;
        for(auto *label:hotkeys->widget()->findChildren<QLabel *>()) gestureTexts.append(label->text());
        for(const auto &gesture:QStringList{EditorGestures::rotationPivotShortcut(),"Ctrl + колесо мыши","Shift + ЛКМ / Shift + рамка","Ctrl + ЛКМ"})
            QVERIFY2(gestureTexts.contains(gesture),qPrintable("Gesture missing from Settings: "+gesture));
        for(auto *button:window.findChildren<QAbstractButton *>()) QVERIFY(!button->text().endsWith("…") && !button->text().endsWith("..."));
        settings.show(); settings.findChild<QListWidget *>()->setCurrentRow(1); QTest::qWait(5);
        for(auto *label:hotkeys->widget()->findChildren<QLabel *>()) if(label->text()=="Экспорт конфигурации ПЛИС:") {
            hotkeys->ensureWidgetVisible(label); break;
        }
        settings.grab().save(QCoreApplication::applicationDirPath()+"/hotkeys-fpga.png");
        for(auto *label:hotkeys->widget()->findChildren<QLabel *>()) if(label->text()==EditorGestures::rotationPivotShortcut()) {
            hotkeys->ensureWidgetVisible(label); break;
        }
        settings.grab().save(QCoreApplication::applicationDirPath()+"/hotkeys-rotation-pivot.png");
    }
    void contextCommandShortcuts() {
        auto *p=ProjectManager::instance(); p->createNewProject("context keys",1024,768,Qt::black);
        {
            LayersPanel panel; panel.resize(600,350); panel.show(); panel.activateWindow(); QTest::qWait(5);
            auto activeName=[&panel,p]() -> QLineEdit * {
                for(auto *name:panel.findChildren<QLineEdit *>("LayerNameEdit")) if(name->property("layerId").toInt()==p->activeLayerId()) return name;
                return nullptr;
            };
            QVERIFY(activeName()); activeName()->setFocus();
            QTest::keySequence(activeName(),QKeySequence("Ctrl+Shift+N")); QTRY_COMPARE(p->editorLayers().size(),2);
            QTest::qWait(5); QVERIFY(activeName());
            QTest::keySequence(activeName(),QKeySequence("Ctrl+Shift+D")); QTRY_COMPARE(p->editorLayers().size(),3);
            QTest::qWait(5); QTest::keySequence(activeName(),QKeySequence("Ctrl+Shift+A")); QVERIFY(p->showAllLayers());
            QTest::qWait(5); QTest::keySequence(activeName(),QKeySequence("F2")); QVERIFY(!activeName()->isReadOnly());
            activeName()->setText("Keyboard layer"); QTest::keyClick(activeName(),Qt::Key_Return);
            QTRY_COMPARE(p->editorLayerName(p->activeLayerId()),QString("Keyboard layer"));
            QTest::qWait(5); QTest::keySequence(activeName(),QKeySequence::SelectAll);
            QTest::keySequence(activeName(),QKeySequence("Ctrl+Shift+M")); QTRY_COMPARE(p->editorLayers().size(),1);
            QTest::qWait(5); QTest::keySequence(activeName(),QKeySequence("Ctrl+Shift+N")); QTRY_COMPARE(p->editorLayers().size(),2);
            QTest::qWait(5); QTest::keySequence(activeName(),QKeySequence("Ctrl+Shift+Delete")); QTRY_COMPARE(p->editorLayers().size(),1);
        }
        p->addObject("rectangle");
        {
            ObjectListPanel panel; panel.resize(400,240); panel.refreshList(); panel.show(); panel.activateWindow(); QTest::qWait(5);
            auto *list=panel.findChild<QListWidget *>(); QVERIFY(list); list->setCurrentRow(0); list->setFocus();
            auto object=p->getObjectAt(0);
            QTest::keySequence(list,QKeySequence("Ctrl+Shift+H")); QVERIFY(!object->isViewVisible());
            QTest::keySequence(list,QKeySequence("Ctrl+Shift+H")); QVERIFY(object->isViewVisible());
            QTest::keySequence(list,QKeySequence("Ctrl+E")); QVERIFY(!object->isExportEnabled());
            QTest::keySequence(list,QKeySequence("Ctrl+E")); QVERIFY(object->isExportEnabled());
            QTest::keySequence(list,QKeySequence("Ctrl+L")); QVERIFY(object->isSelectionLocked());
            QTest::keySequence(list,QKeySequence("Ctrl+L")); QVERIFY(!object->isSelectionLocked());
            QTimer::singleShot(0,&panel,[] { if(auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                if(auto *edit=d->findChild<QLineEdit *>()) edit->setText("Keyboard object"); d->accept();
            }});
            QTest::keySequence(list,QKeySequence("F2")); QCOMPARE(object->customName(),QString("Keyboard object"));
        }
    }
    void aircraftPivotAtEdges() {
        auto *p = ProjectManager::instance();
        p->createNewProject("Pivot", 1024,768,Qt::black); p->addObject("layer3d");
        AircraftPositionPanel panel; panel.resize(1030,438); panel.show(); QTest::qWait(5);
        auto *map = panel.findChild<QWidget *>("AircraftPositionScreen"); QVERIFY(map);
        for (double x : {0.,8191.}) for (double y : {0.,8191.}) {
            QPointF center;
            bool first = true;
            for (double altitude : {0.,16000.}) for (double course : {0.,90.,180.,270.}) {
                p->setAircraftState(x,y,altitude,course,1023); QTest::qWait(1);
                const auto image = map->grab().toImage();
                QRect bounds;
                for (int row=0;row<image.height();++row) for (int col=0;col<image.width();++col) {
                    const QColor c = image.pixelColor(col,row);
                    if (c.red()<25 && c.green()>175 && c.blue()>210)
                        bounds = bounds.united(QRect(col,row,1,1));
                }
                QVERIFY(!bounds.isEmpty());
                QVERIFY(bounds.left()>0 && bounds.top()>0 && bounds.right()<image.width()-1 && bounds.bottom()<image.height()-1);
                if (first) { center=bounds.center(); first=false; }
                QVERIFY2(QLineF(center,bounds.center()).length()<2.5, "Aircraft pivot moved when course or altitude changed");
            }
        }
        panel.grab().save(QCoreApplication::applicationDirPath()+"/aircraft-edge.png");
    }
    void invalidSerialConfig() {
        FpgaUartTransport sender;FpgaUartConfig config;QString error;
        QVERIFY(!sender.startStreaming({},config,&error));QVERIFY(!error.isEmpty());
        config.portName="AvionixNonexistentSerialPort";
        QSignalSpy failed(&sender,&FpgaUartTransport::failed);
        QVERIFY(sender.startStreaming({},config,&error));
        QTRY_COMPARE_WITH_TIMEOUT(failed.count(),1,3000);
        sender.stopStreaming();QVERIFY(!sender.isRunning());
    }
    void panelAndFlight() {
        auto *p=ProjectManager::instance();p->createNewProject("flight",1920,1080,Qt::black);p->addObject("layer3d");
        AircraftPositionPanel panel;
        auto *x=panel.findChild<QDoubleSpinBox *>("AircraftXSpin");
        auto *y=panel.findChild<QDoubleSpinBox *>("AircraftYSpin");
        auto *course=panel.findChild<QDoubleSpinBox *>("AircraftCourseSpin");
        auto *height=panel.findChild<QDoubleSpinBox *>("AircraftAltitudeSpin");
        auto *screen=panel.findChild<QSpinBox *>("AircraftScreenYSpin");
        auto *autoButton=panel.findChild<QToolButton *>("AircraftAutopilotButton");
        QVERIFY(x && y && course && height && screen && autoButton);
        QCOMPARE(screen->value(),1023);QCOMPARE(screen->minimum(),0);QCOMPARE(screen->maximum(),1023);
        for (const auto &size:{QSize(1030,438),QSize(800,360),QSize(1230,650),QSize(1030,370),QSize(1030,420),QSize(1030,480),QSize(800,900),QSize(1600,900)}) {
            panel.resize(size);panel.show();QTest::qWait(1);
            auto *map=panel.findChild<QWidget *>("AircraftPositionScreen");
            QCOMPARE(map->width(),map->height());
            QList<QWidget *> controls={map,x,y,course,height,screen,autoButton,
                panel.findChild<QWidget *>("AircraftCourseKnob"),panel.findChild<QWidget *>("AircraftAltitudeSlider")};
            for(auto *b:panel.findChildren<QToolButton *>("AircraftScreenYButton")) controls.append(b);
            QList<QRect> rectangles;
            for(auto *w:controls) {
                QVERIFY(w);QRect r(w->mapTo(&panel,QPoint()),w->size());QVERIFY(panel.rect().contains(r));
                for(const auto &other:rectangles) QVERIFY2(!r.intersects(other),qPrintable(w->objectName()));
                rectangles.append(r);
            }
            int captionY=-1;
            for(auto *label:panel.findChildren<QLabel *>("AircraftPositionCaption")) {
                if(label->text()=="Координаты" || label->text()=="Тангаж" || label->text()=="Автопилот") {
                    int top=label->mapTo(&panel,QPoint()).y();QVERIFY(captionY<0 || top==captionY);captionY=top;
                }
            }
            if(size==QSize(1600,900) || size==QSize(800,900))
                panel.grab().save(QCoreApplication::applicationDirPath()+QStringLiteral("/panel-%1x%2.png").arg(size.width()).arg(size.height()));
        }
        x->setValue(100);y->setValue(100);course->setValue(0);
        const auto revision=p->sceneRevision();
        autoButton->click();QTest::qWait(160);autoButton->click();
        const double distance=p->threeDViewObject()->aircraftX()-100;
        QVERIFY(distance>0.5 && distance<5); // Скорость зависит от прошедшего времени, а не числа тиков интерфейса.
        QCOMPARE(p->threeDViewObject()->aircraftY(),100.);
        QCOMPARE(p->sceneRevision(),revision);
        QVERIFY(std::fmod(p->threeDViewObject()->aircraftX(),1.)!=0.); // Дробные части координат сохраняются.
        x->setValue(0);y->setValue(100);course->setValue(90);
        autoButton->click();QTest::qWait(80);
        QVERIFY(autoButton->isChecked());QCOMPARE(p->threeDViewObject()->aircraftX(),0.);
        autoButton->click();
        panel.resize(1030,438);QTest::qWait(1);
        panel.grab().save(QCoreApplication::applicationDirPath()+"/protocol-panel.png");
    }
    void wrappingFlight() {
        auto *p=ProjectManager::instance();
        p->createNewProject("wrap",1024,768,Qt::black);p->addObject("layer3d");
        AircraftPositionPanel panel;panel.show();
        auto *button=panel.findChild<QToolButton *>("AircraftAutopilotButton");
        for(int course:{0,90,180,270,45}) {
            const double x=course==0 || course==45 ? 8191 : course==180 ? 0 : 4096;
            const double y=course==90 || course==45 ? 8191 : course==270 ? 0 : 4096;
            p->setAircraftState(x,y,1000.25,course,500);
            button->click();QTest::qWait(90);
            QVERIFY2(button->isChecked(),"Crossing the map edge must keep autopilot active.");
            auto *view=p->threeDViewObject();
            if(course==0 || course==45) QVERIFY(view->aircraftX()<5);
            if(course==90 || course==45) QVERIFY(view->aircraftY()<5);
            if(course==180) QVERIFY(view->aircraftX()>8186);
            if(course==270) QVERIFY(view->aircraftY()>8186);
            button->click();
        }
        QCOMPARE(Layer3dFormat::wrappedPosition(-0.25),8190.75);
        QCOMPARE(Layer3dFormat::wrappedPosition(8191.25),0.25);
        QCOMPARE(Layer3dFormat::wrappedPosition(8191.*3+0.5),0.5);
        QCOMPARE(Layer3dFormat::wrappedPosition(-8191.*3-0.5),8190.5);
    }
    void aircraftKeys() {
        auto *p=ProjectManager::instance();
        p->createNewProject("keys",1024,768,Qt::black);p->addObject("layer3d");
        p->setAircraftState(100,100,1000,45,500);
        AircraftPositionPanel panel;panel.show();panel.activateWindow();
        auto *map=panel.findChild<QWidget *>("AircraftPositionScreen");map->setFocus();
        QTest::keyClick(map,Qt::Key_Left);
        QVERIFY(qAbs(p->threeDViewObject()->aircraftCourse()-44.95)<0.001);
        QTest::keyClick(map,Qt::Key_Right,Qt::ShiftModifier);
        QVERIFY(qAbs(p->threeDViewObject()->aircraftCourse()-45.95)<0.001);
        QTest::keyClick(map,Qt::Key_Up);QCOMPARE(p->threeDViewObject()->aircraftScreenY(),501);
        QTest::keyClick(map,Qt::Key_Down,Qt::ShiftModifier);QCOMPARE(p->threeDViewObject()->aircraftScreenY(),491);
        QTest::keyClick(map,Qt::Key_Plus);QCOMPARE(p->threeDViewObject()->aircraftAltitude(),1000.25);
        QTest::keyClick(map,Qt::Key_Minus,Qt::ShiftModifier);QCOMPARE(p->threeDViewObject()->aircraftAltitude(),990.25);
        QTest::keyClick(map,Qt::Key_Equal);QCOMPARE(p->threeDViewObject()->aircraftAltitude(),990.5);
        auto *x=panel.findChild<QDoubleSpinBox *>("AircraftXSpin");x->setFocus();
        x->selectAll();QTest::keyClicks(x,"123");QTest::keyClick(x,Qt::Key_Return);
        QCOMPARE(p->threeDViewObject()->aircraftX(),123.);
        QCOMPARE(p->threeDViewObject()->aircraftAltitude(),990.5);
        const double course=p->threeDViewObject()->aircraftCourse();
        QTest::keyClick(x,Qt::Key_Left);QCOMPARE(p->threeDViewObject()->aircraftCourse(),course);
        QTest::keyClick(x,Qt::Key_Plus);QTest::keyClick(x,Qt::Key_Equal);
        QCOMPARE(p->threeDViewObject()->aircraftAltitude(),990.5);
    }
    void adaptivePanels() {
        ObjectLibraryPanel library;ViewportSettingsPanel canvas;FpgaStreamingPanel fpga;
        SelectionToolStrip strip;
        for(auto *panel:{static_cast<QWidget *>(&library),static_cast<QWidget *>(&canvas),static_cast<QWidget *>(&fpga),static_cast<QWidget *>(&strip)}) {
            for(const QSize size:{QSize(128,420),QSize(320,96),QSize(900,90)}) {
                panel->resize(size);panel->show();QTest::qWait(5);
                auto *scroll=panel->findChild<QScrollArea *>();QVERIFY(scroll);
                QVERIFY(scroll->horizontalScrollBar()->maximum()==0);
                QList<QRect> occupied;
                for(auto *widget:scroll->widget()->findChildren<QWidget *>()) {
                    if(!qobject_cast<QToolButton *>(widget) && !qobject_cast<QSpinBox *>(widget)) continue;
                    const QRect rect(widget->mapTo(scroll->widget(),QPoint()),widget->size());
                    QVERIFY2(scroll->widget()->rect().contains(rect),qPrintable(panel->objectName()));
                    for(const auto &other:occupied) QVERIFY(!rect.intersects(other));
                    occupied.append(rect);
                }
            }
        }
    }
    void dialogsAndWorkspace() {
        SettingsWindow settings;NewProjectDialog project;
        FontExportDialogEntry entry;entry.fontFamily="Arial";entry.pixelSize=18;
        FontExportDialog fonts({entry});
        for(auto *dialog:{static_cast<QDialog *>(&settings),static_cast<QDialog *>(&project),static_cast<QDialog *>(&fonts)}) {
            dialog->resize(dialog->minimumSize());dialog->show();QTest::qWait(5);
            for(auto *button:dialog->findChildren<QDialogButtonBox *>())
                QVERIFY(dialog->rect().contains(QRect(button->mapTo(dialog,QPoint()),button->size())));
            dialog->grab().save(QCoreApplication::applicationDirPath()+"/"+dialog->objectName()+".png");
            dialog->hide();
        }
        bool found=false;
        for(auto *label:settings.findChildren<QLabel *>()) if(label->text()=="Shift + ↑ / ↓") found=true;
        QVERIFY(found);
        MainWindow window;window.showNormal();window.resize(1100,720);QTest::qWait(10);
        QVERIFY(window.minimumSizeHint().height()<=720);
        window.grab().save(QCoreApplication::applicationDirPath()+"/workspace.png");
        for(auto *dock:window.findChildren<QDockWidget *>()) {
            if(dock->isFloating() || !dock->isVisible()) continue;
            QVERIFY(window.rect().contains(dock->geometry()));
            auto *scroll=dock->findChild<QScrollArea *>();
            if(scroll && scroll->widget() && dynamic_cast<FlowLayout *>(scroll->widget()->layout()))
                QVERIFY2(scroll->verticalScrollBar()->maximum()==0,
                    qPrintable(QString("%1: dock=%2x%3 viewport=%4x%5 required=%6 scroll=%7 body=%8 min=%9 hint=%10")
                        .arg(dock->objectName()).arg(dock->width()).arg(dock->height())
                        .arg(scroll->viewport()->width()).arg(scroll->viewport()->height())
                        .arg(scroll->widget()->layout()->heightForWidth(scroll->viewport()->width()))
                        .arg(scroll->verticalScrollBar()->maximum()).arg(scroll->widget()->height())
                        .arg(scroll->widget()->minimumHeight()).arg(scroll->widget()->sizeHint().height())));
        }
    }
    void fontExportColumnToggles() {
        QList<FontExportDialogEntry> entries;
        for (int i = 0; i < 10; ++i) {
            FontExportDialogEntry entry;
            entry.fontFamily = QString("Font %1").arg(i + 1); entry.pixelSize = 14 + i;
            entry.alphabetGroups = {"latin_upper"};
            if (i % 2 == 0) entry.alphabetGroups.append("digits");
            entries.append(entry);
        }
        FontExportDialog dialog(entries); dialog.resize(1100, 560); dialog.show(); QTest::qWait(5);
        auto *table = dialog.findChild<QTableWidget *>("FontExportTable"); QVERIFY(table);
        const auto toggles = dialog.findChildren<QCheckBox *>("FontAlphabetColumnToggle");
        QCOMPARE(toggles.size(), 6);
        auto toggleFor = [&toggles](const QString &group) -> QCheckBox * {
            for (auto *toggle : toggles) if (toggle->property("alphabetGroup").toString() == group) return toggle;
            return nullptr;
        };
        auto *digits = toggleFor("digits"); auto *upper = toggleFor("latin_upper");
        auto *symbols = toggleFor("symbols"); QVERIFY(digits && upper && symbols);
        QCOMPARE(digits->checkState(), Qt::PartiallyChecked);
        QCOMPARE(upper->checkState(), Qt::Checked); QCOMPARE(symbols->checkState(), Qt::Unchecked);
        QTest::mouseClick(digits, Qt::LeftButton); QCOMPARE(digits->checkState(), Qt::Checked);
        for (const auto &entry : dialog.entries()) {
            QVERIFY(entry.alphabetGroups.contains("digits")); QVERIFY(entry.alphabetGroups.contains("latin_upper"));
            QVERIFY(!entry.alphabetGroups.contains("symbols"));
        }
        QTest::mouseClick(digits, Qt::LeftButton); QCOMPARE(digits->checkState(), Qt::Unchecked);
        for (const auto &entry : dialog.entries()) QVERIFY(!entry.alphabetGroups.contains("digits"));
        table->item(0, 3)->setCheckState(Qt::Checked); QCOMPARE(digits->checkState(), Qt::PartiallyChecked);
        QTest::mouseClick(digits, Qt::LeftButton); QCOMPARE(digits->checkState(), Qt::Checked);
        digits->setFocus(); QTest::keyClick(digits, Qt::Key_Space);
        QCOMPARE(digits->checkState(), Qt::Unchecked);
        symbols->click();
        for (const auto &entry : dialog.entries()) {
            QVERIFY(entry.alphabetGroups.contains("symbols")); QVERIFY(entry.alphabetGroups.contains("latin_upper"));
            QVERIFY(!entry.alphabetGroups.contains("digits"));
        }
        dialog.grab().save(QCoreApplication::applicationDirPath() + "/font-export-column-toggles.png");
        dialog.resize(640, 420); table->setColumnWidth(0, 260); QTest::qWait(5);
        table->horizontalScrollBar()->setValue(table->horizontalScrollBar()->maximum()); QTest::qWait(5);
        const QStringList groups = {"digits", "latin_upper", "latin_lower", "cyrillic_upper", "cyrillic_lower", "symbols"};
        for (int column = 0; column < groups.size(); ++column) {
            auto *toggle = toggleFor(groups[column]);
            const int center = table->horizontalHeader()->sectionViewportPosition(column + 3)
                               + table->columnWidth(column + 3) / 2;
            QVERIFY2(qAbs(toggle->geometry().center().x() - center) <= 1,
                     qPrintable(QString("%1: actual=%2 expected=%3").arg(groups[column]).arg(toggle->geometry().center().x()).arg(center)));
        }
        dialog.grab().save(QCoreApplication::applicationDirPath() + "/font-export-column-toggles-compact.png");
        FontExportDialog empty({});
        for (auto *toggle : empty.findChildren<QCheckBox *>("FontAlphabetColumnToggle")) QVERIFY(!toggle->isEnabled());
    }
    void scaleNamesAndIcons() {
        auto *project = ProjectManager::instance(); QVERIFY(project->createNewProject("Scale names", 1920, 1080, Qt::black));
        const QMap<QString, QString> names = {{"speed_scale", "SpeedScale"}, {"bank_scale", "RollScale"}, {"pitch_scale", "PitchScale"}, {"compass_scale", "CompassScale"}};
        const QMap<QString, QString> icons = {{"speed_scale", "speedscale.svg"}, {"bank_scale", "rollscale.svg"}, {"pitch_scale", "pitchscale.svg"}, {"compass_scale", "compassscale.svg"}};
        for (const auto &descriptor : FpgaSchemaRegistry::instance()->editorObjectCatalog()) {
            if (!names.contains(descriptor.typeName)) continue;
            QCOMPARE(descriptor.iconPath, ":/icons/icons/library/" + icons.value(descriptor.typeName));
            QVERIFY(!QIcon(descriptor.iconPath).isNull());
            QVERIFY(project->addObject(descriptor.typeName) >= 0);
            QCOMPARE(project->getObjectAt(0)->getTypeName(), names.value(descriptor.typeName));
        }
        ObjectListPanel list; list.refreshList(); list.resize(540, 260); list.show(); QTest::qWait(5);
        QSet<QString> labels;
        for (auto *label : list.findChildren<QLabel *>("ObjectListTypeLabel")) labels.insert(label->text());
        QCOMPARE(labels, (QSet<QString>{"SpeedScale", "RollScale", "PitchScale", "CompassScale"}));
        ObjectLibraryPanel library; library.resize(650, 100); library.show(); QTest::qWait(5);
        library.grab().save(QCoreApplication::applicationDirPath() + "/scale-library-icons.png");
    }
    void pitchScalePythonPackets() {
        QFile file(QFileInfo(QString::fromUtf8(PROTOCOL_VECTOR_FILE)).absolutePath() + "/pitch-vectors.json");
        QVERIFY2(file.open(QIODevice::ReadOnly), "Run packet_reference to generate pitch-scale Python vectors.");
        const auto vectors = QJsonDocument::fromJson(file.readAll()).array();
        QVERIFY(vectors.size() >= 130);
        for (const auto &value : vectors) {
            const auto v = value.toObject();
            PitchScaleObject pitch;
            pitch.enabled = v["enable"].toInt(); pitch.scaleMode = v["mode"].toInt();
            pitch.centerX = v["cx"].toDouble(); pitch.centerY = v["cy"].toDouble();
            pitch.pitchAngle = v["pitch"].toDouble(); pitch.rotationAngle = v["rotation"].toDouble();
            const auto hex = testInit("pitch_scale", pitch.serializeParams());
            QCOMPARE(hex.toLower(), v["payload"].toString());
            FpgaHardwareScene scene; scene.width = 1920; scene.height = 1080;
            scene.schemas.insert("pitch_scale", FpgaSchemaRegistry::instance()->buildSchema("pitch_scale"));
            FpgaHardwareObject object; object.type = "pitch_scale"; object.iparams = {hex};
            object.startParamIndex = v["param_id"].toInt(); scene.objects = {object};
            QString error;
            const auto bundle = FpgaPacketCompiler().compile(scene, &error);
            QVERIFY2(bundle.document.isValid(), qPrintable(error));
            QCOMPARE(bundle.packets.size(), 1); QCOMPARE(bundle.packets[0].payloadSize, 19);
            QCOMPARE(bundle.packets[0].bytes.toHex(), v["packet"].toString().toLatin1());
            PitchScaleObject restored;
            restored.parse(hex, scene.schemas.value("pitch_scale"));
            QCOMPARE(testInit("pitch_scale", restored.serializeParams()), hex);
        }
    }
    void pitchScaleProjectAndPipeline() {
        auto *p = ProjectManager::instance(); QString error; QTemporaryDir temp;
        QVERIFY(p->createNewProject("Two scales", 1920, 1080, QColor("#303840")));
        for (const auto &type : {"speed_scale", "pitch_scale", "speed_scale", "pitch_scale"}) QVERIFY(p->addObject(type) >= 0);
        auto pitch = qSharedPointerDynamicCast<PitchScaleObject>(p->getObjectAt(0)); QVERIFY(pitch);
        QCOMPARE(testInit("pitch_scale", pitch->serializeParams()).toLower(), QString("00000000000000000000000000000000870f01"));
        QVERIFY(p->setObjectProperty(pitch.data(), "Режим шкалы", "Логарифмическая"));
        QVERIFY(p->setObjectProperty(pitch.data(), "Тангаж (°)", "-10.5"));
        QVERIFY(p->setObjectProperty(pitch.data(), "Угол (°)", "-30"));
        QCOMPARE(testInit("pitch_scale", pitch->serializeParams()).toLower(), QString("000000000000000000000003c403eb00870f03"));
        QVERIFY(p->undo());
        QCOMPARE(qSharedPointerDynamicCast<PitchScaleObject>(p->getObjectAt(0))->rotationAngle, 0.);
        QVERIFY(p->redo()); pitch = qSharedPointerDynamicCast<PitchScaleObject>(p->getObjectAt(0));
        QCOMPARE(pitch->rotationAngle, -30.);
        pitch->moveBy(.125, .375); // Метаданные сохраняют дробную позицию до упаковки в целые пиксели.
        const auto properties = pitch->getProperties();
        const auto before = p->buildCompiledFpgaXml();
        const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(bundle.document.isValid(), qPrintable(error));
        QVERIFY(bundle.document.memories.isEmpty()); QCOMPARE(bundle.packets.size(), 8);
        for (int i = 0; i < bundle.packets.size(); ++i) {
            QCOMPARE(bundle.packets[i].type, FpgaPacketType::Parameter);
            QCOMPARE(bundle.packets[i].objId, i);
        }
        QCOMPARE(bundle.document.objects[0].type, QString("speed_scale"));
        QCOMPARE(bundle.document.objects[0].iparams, qSharedPointerDynamicCast<RibbonScaleObject>(p->getObjectAt(3))->serializeWords());
        QCOMPARE(bundle.document.objects[1].startParamIndex, 3);
        QCOMPARE(bundle.document.objects[2].iparams, qSharedPointerDynamicCast<RibbonScaleObject>(p->getObjectAt(1))->serializeWords());
        QCOMPARE(bundle.document.objects[3].startParamIndex, 7);
        const auto config = FpgaPipelineConfig::fromScene(bundle.document, &error);
        QVERIFY2(config.isValid(), qPrintable(error)); QCOMPARE(config.parameterCount(), 8);
        QCOMPARE(config.stages.size(), 4);
        for (int i = 0; i < 4; ++i) {
            QCOMPARE(config.stages[i].type, i % 2 ? 8 : 6);
            QCOMPARE(config.stages[i].parameterCount, i % 2 ? 1 : 3);
            QCOMPARE(config.stages[i].ramId, 0);
        }
        QVERIFY(config.systemVerilog().contains("TYPE_PITCH_SCALE = 8"));
        QVERIFY(p->saveToFile(temp.filePath("scales.xml")));
        QVERIFY2(p->loadFromFile(temp.filePath("scales.xml")), qPrintable(p->lastErrorMessage()));
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), before.toByteArray());
        QCOMPARE(p->getObjectAt(0)->getProperties(), properties);

        // Отключённая от экспорта шкала сохраняется без банков и аппаратного объекта.
        QVERIFY(p->setObjectExportEnabled(0, false));
        QVERIFY(p->saveToFile(temp.filePath("disabled.xml")));
        QVERIFY(p->loadFromFile(temp.filePath("disabled.xml")));
        QCOMPARE(p->getObjectAt(0)->getProperties(), properties); QVERIFY(!p->getObjectAt(0)->isExportEnabled());
        const auto disabled = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(disabled.document.isValid(), qPrintable(error)); QCOMPARE(disabled.packets.size(), 7);
    }
    void pitchScaleValidationAndMovement() {
        auto *p = ProjectManager::instance();
        QVERIFY(p->createNewProject("Pitch on small canvas", 640, 480, Qt::black));
        QVERIFY(p->addObject("pitch_scale") >= 0);
        auto pitch = qSharedPointerDynamicCast<PitchScaleObject>(p->getObjectAt(0)); QVERIFY(pitch);
        QCOMPARE(pitch->centerX, 320.); QCOMPARE(pitch->centerY, 240.);
        QVERIFY(!pitch->canResize()); QVERIFY(pitch->supportsRotationHandle());
        for (const auto &invalid : QList<QPair<QString, QString>>{{"Тангаж (°)", "90.1"}, {"Тангаж (°)", "-90.1"},
            {"Угол (°)", "180.1"}, {"Центр X", "4096"}, {"Центр Y", "-1"}, {"Режим шкалы", "2"}, {"Тангаж (°)", "nan"}}) {
            const auto params = pitch->serializeParams();
            QVERIFY(!pitch->setObjectProperty(invalid.first, invalid.second)); QCOMPARE(pitch->serializeParams(), params);
        }
        QVERIFY(p->setObjectProperty(pitch.data(), "Тангаж (°)", "7"));
        QCOMPARE(pitch->centerY, 240.); // Не выравнивать длинную лестницу по верхнему краю.
        pitch->moveBy(12, 15); CanvasGeometry::keepInside(pitch.data(), 640, 480);
        QCOMPARE(pitch->centerX, 332.); QCOMPARE(pitch->centerY, 255.);
        ViewportPanel viewport; viewport.setSelectedIndexes({0});
        QTest::keyClick(&viewport, Qt::Key_Down);
        QCOMPARE(pitch->centerY, 256.);

        const auto baseline = p->buildCompiledFpgaXml(); QString error;
        auto invalid = baseline.cloneNode(true).toDocument();
        auto object = invalid.documentElement().firstChildElement("objects").firstChildElement("pitch_scale");
        object.appendChild(object.firstChildElement("init").cloneNode(true));
        QVERIFY(!FpgaSchemaRegistry::instance()->validateXml(invalid, &error));
        invalid = baseline.cloneNode(true).toDocument();
        object = invalid.documentElement().firstChildElement("objects").firstChildElement("pitch_scale");
        object.appendChild(invalid.createElement("data"));
        QVERIFY(!FpgaSchemaRegistry::instance()->validateXml(invalid, &error));
        invalid = baseline.cloneNode(true).toDocument();
        object = invalid.documentElement().firstChildElement("objects").firstChildElement("pitch_scale");
        QString hex = object.firstChildElement("init").text();
        BitParser::inject(hex, PitchScaleFormat::pitchOffset, 16, 90 * 128 + 1);
        object.firstChildElement("init").firstChild().setNodeValue(hex);
        QVERIFY(!FpgaSchemaRegistry::instance()->validateXml(invalid, &error));
        pitch->pitchAngle = 100; // Проверить до inject(), который маскирует значения.
        QVERIFY(!FpgaProjectPacketBuilder::buildCurrentProject(&error).document.isValid()); QVERIFY(!error.isEmpty());
    }
    void pitchScalePreviewAndSimulator() {
        const QColor background("#303840");
        QImage contact(1920, 480, QImage::Format_ARGB32); contact.fill(background);
        for (int mode : {0, 1}) for (double angle : {0., 20., -90., 180.}) {
            PitchScaleObject pitch; pitch.centerX = 320; pitch.centerY = 240;
            pitch.pitchAngle = 7; pitch.scaleMode = mode; pitch.rotationAngle = angle;
            FpgaHardwareScene scene; scene.width = 640; scene.height = 480; scene.backgroundColor = background;
            scene.schemas.insert("pitch_scale", FpgaSchemaRegistry::instance()->buildSchema("pitch_scale"));
            FpgaHardwareObject object; object.type = "pitch_scale"; object.iparams = {testInit("pitch_scale", pitch.serializeParams())};
            scene.objects = {object}; QString error;
            const auto bundle = FpgaPacketCompiler().compile(scene, &error); QVERIFY2(bundle.document.isValid(), qPrintable(error));
            FpgaSimulator sim; sim.loadBundle(bundle); const auto rendered = sim.renderFrame();
            QImage editor(640, 480, QImage::Format_ARGB32); editor.fill(background);
            { QPainter painter(&editor); pitch.draw(painter); }
            QCOMPARE(rendered, editor); QVERIFY(rendered != QImage());
            if (angle == 0) {
                const auto tickColor = rendered.pixelColor(380, mode == 0 ? 288 : 340);
                QVERIFY(tickColor != background && tickColor != Qt::black); // Риска +5° при тангаже +7°.
            }
            QCOMPARE(rendered.pixelColor(320, 240), background); // Центральный разрыв прозрачен.
            pitch.enabled = false;
            QImage disabled(640, 480, QImage::Format_ARGB32); disabled.fill(background);
            { QPainter painter(&disabled); pitch.draw(painter); }
            QImage empty(640, 480, QImage::Format_ARGB32); empty.fill(background); QCOMPARE(disabled, empty);
            if (angle == 0 || (mode == 1 && angle == 20)) {
                const int panel = mode == 0 ? 0 : (angle == 0 ? 1 : 2);
                QPainter painter(&contact); painter.drawImage(panel * 640, 0, editor);
            }
        }
        QVERIFY(std::abs(PitchScaleObject::tickOffset(-17, 1) - 440.4) < .001);
        QVERIFY(std::abs(PitchScaleObject::tickOffset(13, 1) + 380.8) < .1);
        // В линейном режиме все шаги одинаковы; в логарифмическом сжимаются вдали от центра.
        QCOMPARE(PitchScaleObject::tickOffset(20, 0), 2 * PitchScaleObject::tickOffset(10, 0));
        QVERIFY(std::abs(PitchScaleObject::tickOffset(20, 1)) < 2 * std::abs(PitchScaleObject::tickOffset(10, 1)));
        QVERIFY(contact.save(QCoreApplication::applicationDirPath() + "/pitch-scales.png"));

        MainWindow window; window.showNormal(); window.resize(1400, 900);
        auto *p = ProjectManager::instance();
        QVERIFY(p->createNewProject("Pitch scale preview", 1920, 1080, background));
        QVERIFY(p->addObject("pitch_scale") >= 0);
        auto pitch = p->getObjectAt(0);
        QVERIFY(p->setObjectProperty(pitch.data(), "Режим шкалы", "Логарифмическая"));
        QVERIFY(p->setObjectProperty(pitch.data(), "Тангаж (°)", "7"));
        QVERIFY(p->setObjectProperty(pitch.data(), "Угол (°)", "20"));
        QTest::qWait(10);
        auto *viewport = window.findChild<ViewportPanel *>(); QVERIFY(viewport);
        viewport->setSelectedIndexes({0}); viewport->selectionChanged({0}); QTest::qWait(10);
        auto *library = window.findChild<ObjectLibraryPanel *>(); QVERIFY(library);
        QSet<QString> titles;
        for (auto *button : library->findChildren<QToolButton *>()) titles.insert(button->statusTip());
        QVERIFY(titles.contains("Шкала скорости")); QVERIFY(titles.contains("Шкала тангажа"));
        QVERIFY(titles.contains("Шкала крена"));
        QVERIFY(!QIcon(":/icons/icons/library/rollscale.svg").isNull());
        QVERIFY(!QIcon(":/icons/icons/library/pitchscale.svg").isNull());
        QVERIFY(!QIcon(":/icons/icons/library/speedscale.svg").isNull());
        QVERIFY(window.grab().save(QCoreApplication::applicationDirPath() + "/pitch-workspace.png"));
    }
    void bankScalePythonPackets() {
        QFile file(QFileInfo(QString::fromUtf8(PROTOCOL_VECTOR_FILE)).absolutePath() + "/bank-vectors.json");
        QVERIFY2(file.open(QIODevice::ReadOnly), "Run packet_reference to generate bank-scale Python vectors.");
        const auto vectors = QJsonDocument::fromJson(file.readAll()).array();
        QVERIFY(vectors.size() >= 130);
        for (const auto &value : vectors) {
            const auto v = value.toObject();
            BankScaleObject bank;
            bank.enabled = v["enable"].toInt(); bank.centerX = v["cx"].toDouble(); bank.centerY = v["cy"].toDouble();
            bank.bankAngle = v["bank"].toDouble(); bank.radius = v["radius"].toInt();
            bank.tickColor = QColor(v["tick"].toString()); bank.mark20Color = QColor(v["mark20"].toString());
            bank.colorValid = v["valid"].toInt();
            QVERIFY(bank.hasValidParameters());
            const auto hex = testInit("bank_scale", bank.serializeParams());
            QCOMPARE(hex.toLower(), v["payload"].toString());
            FpgaHardwareScene scene; scene.width = 1920; scene.height = 1080;
            scene.schemas.insert("bank_scale", FpgaSchemaRegistry::instance()->buildSchema("bank_scale"));
            FpgaHardwareObject object; object.type = "bank_scale"; object.iparams = {hex};
            object.startParamIndex = v["param_id"].toInt(); scene.objects = {object};
            QString error; const auto bundle = FpgaPacketCompiler().compile(scene, &error);
            QVERIFY2(bundle.document.isValid(), qPrintable(error));
            QVERIFY(bundle.document.memories.isEmpty());
            QCOMPARE(bundle.packets.size(), 1); QCOMPARE(bundle.packets[0].payloadSize, 19);
            QCOMPARE(bundle.packets[0].bytes.toHex(), v["packet"].toString().toLatin1());
            BankScaleObject restored; restored.parse(hex, scene.schemas.value("bank_scale"));
            QCOMPARE(testInit("bank_scale", restored.serializeParams()), hex);
        }
    }
    void bankScaleProjectAndPipeline() {
        auto *p = ProjectManager::instance(); QString error; QTemporaryDir temp;
        QVERIFY(p->createNewProject("Three scales", 1920, 1080, Qt::black));
        for (const auto &type : {"speed_scale", "pitch_scale", "bank_scale"}) QVERIFY(p->addObject(type) >= 0);
        auto bank = qSharedPointerDynamicCast<BankScaleObject>(p->getObjectAt(0)); QVERIFY(bank);
        QCOMPARE(bank->centerX, 960.); QCOMPARE(bank->centerY, 540.); QCOMPARE(bank->radius, 78);
        QVERIFY(p->setObjectProperty(bank.data(), "Крен (°)", "-30.5"));
        QVERIFY(p->setObjectProperty(bank.data(), "Цвет рисок", "#123456"));
        QVERIFY(p->setObjectProperty(bank.data(), "Цвет отметок 20°", "#ABCDEF"));
        QVERIFY(p->setObjectProperty(bank.data(), "Применять цвета", "нет"));
        QVERIFY(p->undo());
        QVERIFY(qSharedPointerDynamicCast<BankScaleObject>(p->getObjectAt(0))->colorValid);
        QVERIFY(p->redo()); bank = qSharedPointerDynamicCast<BankScaleObject>(p->getObjectAt(0));
        QVERIFY(!bank->colorValid); bank->moveBy(.125, .375);
        QVERIFY(!p->setObjectProperty(bank.data(), "Радиус", "123"));
        QCOMPARE(bank->serializeParams().value("radius"), 0u);
        const auto properties = bank->getProperties();
        const auto before = p->buildCompiledFpgaXml();
        const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(bundle.document.isValid(), qPrintable(error));
        QVERIFY(bundle.document.memories.isEmpty()); QCOMPARE(bundle.packets.size(), 5);
        QCOMPARE(bundle.document.objects[0].iparams, qSharedPointerDynamicCast<RibbonScaleObject>(p->getObjectAt(2))->serializeWords());
        QCOMPARE(bundle.document.objects[1].type, QString("pitch_scale"));
        QCOMPARE(bundle.document.objects[1].startParamIndex, 3);
        QCOMPARE(bundle.document.objects[2].type, QString("bank_scale"));
        QCOMPARE(bundle.document.objects[2].startParamIndex, 4);
        const auto config = FpgaPipelineConfig::fromScene(bundle.document, &error);
        QVERIFY2(config.isValid(), qPrintable(error)); QCOMPARE(config.parameterCount(), 5);
        QCOMPARE(config.stages.size(), 3); QCOMPARE(config.stages[2].type, 9);
        QCOMPARE(config.stages[2].parameterCount, 1); QCOMPARE(config.stages[2].ramId, 0);
        QVERIFY(config.systemVerilog().contains("TYPE_ROLL_SCALE = 9"));
        QVERIFY(p->saveToFile(temp.filePath("scales.xml")));
        QVERIFY2(p->loadFromFile(temp.filePath("scales.xml")), qPrintable(p->lastErrorMessage()));
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), before.toByteArray());
        QCOMPARE(p->getObjectAt(0)->getProperties(), properties);
        QCOMPARE(qSharedPointerDynamicCast<BankScaleObject>(p->getObjectAt(0))->radius, 78);
        QVERIFY(p->setObjectExportEnabled(0, false));
        QVERIFY(p->saveToFile(temp.filePath("disabled.xml")));
        QVERIFY(p->loadFromFile(temp.filePath("disabled.xml")));
        QCOMPARE(p->getObjectAt(0)->getProperties(), properties);
        QVERIFY(!p->getObjectAt(0)->isExportEnabled());
        QCOMPARE(FpgaProjectPacketBuilder::buildCurrentProject(&error).packets.size(), 4);
        // При отсутствии дублирующих parameters восстанавливаем шкалу из init.
        QDomDocument saved; QVERIFY(ProjectXmlFile::read(temp.filePath("scales.xml"), &saved, &error));
        auto object = saved.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object");
        while (!object.isNull() && object.attribute("type") != "bank_scale") object = object.nextSiblingElement("object");
        QVERIFY(!object.isNull()); object.removeChild(object.firstChildElement("parameters"));
        if (saved.firstChild().isProcessingInstruction()) saved.removeChild(saved.firstChild());
        const auto hardware = temp.filePath("from-init.xml"); QVERIFY(ProjectXmlFile::write(hardware, saved, &error));
        QVERIFY2(p->loadFromFile(hardware), qPrintable(p->lastErrorMessage()));
        bank = qSharedPointerDynamicCast<BankScaleObject>(p->getObjectAt(0)); QVERIFY(bank);
        QCOMPARE(bank->radius, 0); QCOMPARE(bank->centerX, 960.); QCOMPARE(bank->centerY, 540.);
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), before.toByteArray());
        // Старые проекты с ненулевым radius открываются, но новый резерв уже не отправляется.
        auto legacyBank = saved.documentElement().firstChildElement("objects").firstChildElement("bank_scale");
        QString legacyWord = legacyBank.firstChildElement("init").text();
        BitParser::inject(legacyWord, BankScaleFormat::radiusOffset, 12, 123);
        legacyBank.firstChildElement("init").firstChild().setNodeValue(legacyWord);
        auto parameters = saved.createElement("parameters");
        parameters.setAttribute("enabled", "true"); parameters.setAttribute("center-x", bank->centerX);
        parameters.setAttribute("center-y", bank->centerY); parameters.setAttribute("bank-angle", bank->bankAngle);
        parameters.setAttribute("radius", 123); parameters.setAttribute("tick-color", bank->tickColor.name(QColor::HexArgb));
        parameters.setAttribute("mark20-color", bank->mark20Color.name(QColor::HexArgb)); parameters.setAttribute("color-valid", "false");
        object.appendChild(parameters);
        QVERIFY(ProjectXmlFile::write(hardware, saved, &error));
        QVERIFY2(p->loadFromFile(hardware), qPrintable(p->lastErrorMessage()));
        QCOMPARE(qSharedPointerDynamicCast<BankScaleObject>(p->getObjectAt(0))->radius, 123);
        const auto migrated = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(migrated.document.isValid(), qPrintable(error));
        QCOMPARE(BitParser::extract(migrated.document.objects[2].iparams[0], BankScaleFormat::radiusOffset, 12), 0u);
    }
    void bankScaleValidationAndFixedSizes() {
        auto *p = ProjectManager::instance();
        QVERIFY(p->createNewProject("Fixed scales", 640, 480, Qt::black));
        QVERIFY(p->addObject("bank_scale") >= 0);
        auto bank = qSharedPointerDynamicCast<BankScaleObject>(p->getObjectAt(0)); QVERIFY(bank);
        QCOMPARE(bank->centerX, 320.); QCOMPARE(bank->centerY, 240.);
        QVERIFY(!bank->canResize()); QVERIFY(bank->supportsRotationHandle());
        QVERIFY(!p->isObjectPropertyEditable(bank.data(), "Радиус"));
        for (const auto &invalid : QList<QPair<QString, QString>>{{"Крен (°)", "180.1"}, {"Крен (°)", "-180.1"},
            {"Крен (°)", "nan"}, {"Центр X", "4096"}, {"Центр Y", "-1"},
            {"Радиус", "4096"}, {"Радиус", "-1"}, {"Радиус", "1.5"},
            {"Цвет рисок", "bad-color"}, {"Цвет отметок 20°", "#80123456"}}) {
            const auto params = bank->serializeParams();
            QVERIFY(!bank->setObjectProperty(invalid.first, invalid.second)); QCOMPARE(bank->serializeParams(), params);
        }
        bank->moveBy(12, 15); CanvasGeometry::keepInside(bank.data(), 640, 480);
        QCOMPARE(bank->centerX, 332.); QCOMPARE(bank->centerY, 255.);
        ViewportPanel viewport; viewport.setSelectedIndexes({0});
        QTest::keyClick(&viewport, Qt::Key_Down); QCOMPARE(bank->centerY, 256.);
        const auto baseline = p->buildCompiledFpgaXml(); QString error;
        for (int variant = 0; variant < 5; ++variant) {
            auto invalid = baseline.cloneNode(true).toDocument();
            auto object = invalid.documentElement().firstChildElement("objects").firstChildElement("bank_scale");
            if (variant == 0) object.appendChild(object.firstChildElement("init").cloneNode(true));
            else if (variant == 1) object.appendChild(invalid.createElement("data"));
            else {
                QString hex = object.firstChildElement("init").text();
                if (variant == 2) BitParser::inject(hex, BankScaleFormat::bankOffset, 16, 180 * 128 + 1);
                if (variant == 3) BitParser::inject(hex, BankScaleFormat::reservedFlagOffset, 1, 1);
                if (variant == 4) BitParser::inject(hex, BankScaleFormat::reservedAngleOffset, 16, 1);
                object.firstChildElement("init").firstChild().setNodeValue(hex);
            }
            QVERIFY(!FpgaSchemaRegistry::instance()->validateXml(invalid, &error)); QVERIFY(!error.isEmpty());
        }
        bank->bankAngle = 181;
        QVERIFY(!FpgaProjectPacketBuilder::buildCurrentProject(&error).document.isValid());
        PitchScaleObject pitch;
        const auto bounds = pitch.getBoundingRect();
        QCOMPARE(bounds.size(), QSizeF(280, 1080));
        for (int mode : {0, 1}) for (double angle : {-90., 0., 90.}) {
            pitch.pitchAngle = angle; pitch.scaleMode = mode;
            QCOMPARE(pitch.getBoundingRect(), bounds);
        }
    }
    void bankScalePreviewAndSimulator() {
        const QColor background("#303840");
        for (double angle : {-180., -45., 0., 20., 90., 180.}) for (bool colors : {false, true}) {
            BankScaleObject bank; bank.centerX = 320; bank.centerY = 240;
            bank.bankAngle = angle; bank.colorValid = colors;
            bank.tickColor = QColor("#12ABCD"); bank.mark20Color = QColor("#FF1234");
            FpgaHardwareScene scene; scene.width = 640; scene.height = 480; scene.backgroundColor = background;
            scene.schemas.insert("bank_scale", FpgaSchemaRegistry::instance()->buildSchema("bank_scale"));
            FpgaHardwareObject object; object.type = "bank_scale"; object.iparams = {testInit("bank_scale", bank.serializeParams())};
            scene.objects = {object}; QString error;
            const auto bundle = FpgaPacketCompiler().compile(scene, &error); QVERIFY2(bundle.document.isValid(), qPrintable(error));
            FpgaSimulator sim; sim.loadBundle(bundle);
            QImage editor(640, 480, QImage::Format_ARGB32); editor.fill(background);
            { QPainter painter(&editor); bank.draw(painter); }
            QCOMPARE(sim.renderFrame(), editor);
            const auto bounds = bank.getBoundingRect();
            bank.radius = 4095; QCOMPARE(bank.getBoundingRect(), bounds);
            QImage fixed(640, 480, QImage::Format_ARGB32); fixed.fill(background);
            { QPainter painter(&fixed); bank.draw(painter); } QCOMPARE(fixed, editor);
            bank.enabled = false;
            QImage disabled(640, 480, QImage::Format_ARGB32); disabled.fill(background);
            { QPainter painter(&disabled); bank.draw(painter); }
            QImage empty(640, 480, QImage::Format_ARGB32); empty.fill(background); QCOMPARE(disabled, empty);
            QVERIFY(editor != empty);
            if (angle == 0) {
                QCOMPARE(editor.pixelColor(320, 80), background); // Центральной риски больше нет.
                int marked = 0;
                for (int y = 0; y < editor.height(); ++y) for (int x = 0; x < editor.width(); ++x)
                    if (editor.pixelColor(x, y) == (colors ? bank.mark20Color : QColor("#9C4868"))) ++marked;
                QVERIFY(marked > 0);
            }
        }
    }
    void bankScaleReferenceTicks() {
        BankScaleObject bank;
        const QColor background("#303840");
        QImage preview(1920, 1080, QImage::Format_ARGB32); preview.fill(background);
        { QPainter painter(&preview); bank.draw(painter); }
        QVERIFY(preview.save(QCoreApplication::applicationDirPath() + "/roll-scale-reference.png"));
        const auto hasColor = [&](QPointF position, QColor color) {
            const auto pixel = position.toPoint();
            for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                const auto actual = preview.pixelColor(pixel + QPoint(dx, dy));
                // При повороте Qt может округлять канал RGB на один уровень.
                if (qAbs(actual.red() - color.red()) <= 1 && qAbs(actual.green() - color.green()) <= 1
                    && qAbs(actual.blue() - color.blue()) <= 1) return true;
            }
            return false;
        };
        for (int side : {-1, 1}) for (int angle : {0, 10, 20, 30}) {
            QTransform transform; transform.translate(960 + side * 16, 540); transform.rotate(side * (90 + angle));
            const auto middle = transform.map(QPointF(0, -161));
            const auto edge = transform.map(QPointF(0, -173));
            QVERIFY2(hasColor(edge, angle == 20 ? bank.mark20Color : bank.tickColor),
                     qPrintable(QString("side=%1 angle=%2").arg(side).arg(angle)));
            // Все восемь рисок закрашены: шесть серых и две отметки 20°.
            QVERIFY2(hasColor(middle, angle == 20 ? bank.mark20Color : bank.tickColor),
                     qPrintable(QString("side=%1 angle=%2: fill").arg(side).arg(angle)));
            QVERIFY(!hasColor(middle, background));
        }
        // Удалены прежние центральная риска и верхние подписи 30/45/60.
        for (int y = 273; y < 530; ++y) for (int x = 760; x < 1160; ++x)
            QCOMPARE(preview.pixelColor(x, y), background);
        // Единственное значение «30» подписано под крайними рисками с двух сторон.
        for (int side : {-1, 1}) {
            const int center = qRound(960 + side * (139.43 + 16));
            int pixels = 0;
            for (int y = 630; y < 655; ++y) for (int x = center - 18; x < center + 18; ++x)
                if (preview.pixelColor(x, y) == bank.tickColor) ++pixels;
            QCOMPARE(pixels, 306); // 34 ячейки цифр 5×7, по 3×3 пикселя.
        }
    }
    void bankScaleTicksFollowRotationPivot() {
        const QColor mark20("#9C4868");
        auto render = [](BankScaleObject &bank) {
            QImage frame(1920, 1600, QImage::Format_ARGB32); frame.fill(Qt::black);
            QPainter painter(&frame); bank.draw(painter); return frame;
        };
        auto markCenter = [&](const QImage &frame, const QPointF &near) {
            qint64 sumX = 0, sumY = 0; int count = 0;
            for (int y = 0; y < frame.height(); ++y) {
                const auto *row = reinterpret_cast<const QRgb *>(frame.constScanLine(y));
                for (int x = 0; x < frame.width(); ++x) if (row[x] == mark20.rgba()
                    && QLineF(QPointF(x, y), near).length() < 32) {
                    sumX += x; sumY += y; ++count;
                }
            }
            return count ? QPointF(double(sumX) / count, double(sumY) / count) : QPointF(-1, -1);
        };
        for (const auto &localPivot : {QPointF(.5, .5), QPointF(.2, .8), QPointF(.5, .9)}) {
            BankScaleObject initial; initial.centerX = 960; initial.centerY = 800;
            initial.setEditorRotationPivot(localPivot);
            const auto pivot = initial.rotationCenter();
            // Следим за одной отметкой: разное число пикселей двух тонких рисок
            // при повороте может смещать их общий растровый центр масс.
            QTransform mark; mark.translate(initial.centerX + BankScaleFormat::sideOffset, initial.centerY); mark.rotate(110);
            const auto original = markCenter(render(initial), mark.map(QPointF(0,
                -BankScaleFormat::fixedRadius + BankScaleFormat::tickLength / 2.0)));
            QVERIFY(original.x() > 0);
            for (double angle : {-180., -90., 30., 90., 135., 180.}) {
                auto bank = qSharedPointerDynamicCast<BankScaleObject>(initial.clone()); QVERIFY(bank);
                bank->setRotation(angle);
                // Аппаратные координаты центра округляются до целых пикселей.
                QVERIFY(QLineF(bank->rotationCenter(), pivot).length() < 1);
                QTransform rotation; rotation.rotate(angle);
                const auto expected = pivot + rotation.map(original - pivot);
                const auto frame = render(*bank);
                const auto actual = markCenter(frame, expected); QVERIFY(actual.x() > 0);
                // Упаковка округляет центр до пикселя, растеризация меняет края рисок.
                QVERIFY2(QLineF(actual, expected).length() < 2,
                    qPrintable(QString("angle=%1 actual=(%2,%3) expected=(%4,%5)")
                        .arg(angle).arg(actual.x()).arg(actual.y()).arg(expected.x()).arg(expected.y())));
                FpgaHardwareScene scene; scene.width = frame.width(); scene.height = frame.height(); scene.backgroundColor = Qt::black;
                scene.schemas.insert("bank_scale", FpgaSchemaRegistry::instance()->buildSchema("bank_scale"));
                FpgaHardwareObject object; object.type = "bank_scale";
                object.iparams = {testInit("bank_scale", bank->serializeParams())}; scene.objects = {object};
                QString error; const auto bundle = FpgaPacketCompiler().compile(scene, &error);
                QVERIFY2(bundle.document.isValid(), qPrintable(error));
                FpgaSimulator sim; sim.loadBundle(bundle); QCOMPARE(sim.renderFrame(), frame);
                if (localPivot == QPointF(.5, .9) && angle == 30)
                    QVERIFY(frame.save(QCoreApplication::applicationDirPath() + "/roll-scale-pivot.png"));
            }
        }
    }
    void compassEnableAndLegacyXml() {
        auto *p = ProjectManager::instance(); QTemporaryDir temp; QString error;
        p->createNewProject("Compass enable", 1920, 1080, Qt::black); p->addObject("compass_scale");
        auto compass = qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0)); QVERIFY(compass);
        QVERIFY(compass->enabled);
        const auto enabled = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto enabledWord = enabled.document.objects.first().iparams.first();
        QCOMPARE(BitParser::extract(enabledWord, 0, 1), quint32(1));
        QVERIFY(p->setObjectProperty(compass.data(), "Включен", "нет"));
        QVERIFY(p->undo()); QVERIFY(qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0))->enabled);
        QVERIFY(p->redo()); QVERIFY(!qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0))->enabled);
        const auto disabled = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto disabledWord = disabled.document.objects.first().iparams.first();
        auto restoredWord = disabledWord; BitParser::inject(restoredWord, 0, 1, 1); QCOMPARE(restoredWord, enabledWord);
        FpgaSimulator sim; sim.loadBundle(disabled);
        QImage blank(1920, 1080, QImage::Format_ARGB32); blank.fill(Qt::black); QCOMPARE(sim.renderFrame(), blank);
        const auto path = temp.filePath("compass.xml"); QVERIFY(p->saveToFile(path)); QVERIFY(p->loadFromFile(path));
        QVERIFY(!qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0))->enabled);
        QVERIFY(p->setObjectProperty(p->getObjectAt(0).data(), "Включен", "да")); QVERIFY(p->saveToFile(path));
        QDomDocument legacy; QVERIFY(ProjectXmlFile::read(path, &legacy, &error));
        auto schema = legacy.documentElement().firstChildElement("parameters").firstChildElement("compass_scale");
        schema.removeChild(schema.firstChildElement("enable")); schema.firstChildElement("reserved").setAttribute("offset", 0);
        schema.firstChildElement("reserved").setAttribute("size", 2);
        auto init = legacy.documentElement().firstChildElement("objects").firstChildElement("compass_scale").firstChildElement("init");
        auto word = init.text(); BitParser::inject(word, 0, 1, 0); init.firstChild().setNodeValue(word);
        legacy.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object")
            .firstChildElement("parameters").removeAttribute("enabled");
        const auto before = legacy.toByteArray();
        const auto source = FpgaCompiledDocument::fromDomDocument(legacy, &error); QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(source.objects.first().iparams.first(), enabledWord); QCOMPARE(legacy.toByteArray(), before);
        QDomDocument legacyFile; legacyFile.appendChild(legacyFile.importNode(legacy.documentElement(), true));
        const auto oldPath = temp.filePath("legacy.xml"); QVERIFY(ProjectXmlFile::write(oldPath, legacyFile, &error));
        QVERIFY2(p->loadFromFile(oldPath), qPrintable(p->lastErrorMessage()));
        QVERIFY(qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0))->enabled);
        QCOMPARE(FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)), FpgaUartTransport::sceneBytes(enabled));
    }
    void compassScalePythonPackets() {
        QFile file(QFileInfo(QString::fromUtf8(PROTOCOL_VECTOR_FILE)).absolutePath() + "/compass-vectors.json");
        QVERIFY2(file.open(QIODevice::ReadOnly), "Run packet_reference to generate compass vectors.");
        const auto vectors = QJsonDocument::fromJson(file.readAll()).array();
        QVERIFY(vectors.size() > 140);
        for (const auto &entry : vectors) {
            const auto v = entry.toObject();
            CompassScaleObject compass; compass.enabled = v["enabled"].toInt();
            compass.positionY = v["y"].toDouble(); compass.courseAngle = v["course"].toDouble();
            compass.color = QColor::fromRgb(v["color"].toInt());
            QVERIFY(compass.hasValidParameters());
            const auto hex = testInit("compass_scale", compass.serializeParams());
            QCOMPARE(hex.toLower(), v["payload"].toString());
            FpgaHardwareScene scene; scene.width = 640; scene.height = 480;
            scene.schemas.insert("compass_scale", FpgaSchemaRegistry::instance()->buildSchema("compass_scale"));
            FpgaHardwareObject object; object.type = "compass_scale"; object.iparams = {hex};
            object.startParamIndex = v["param_id"].toInt(); scene.objects = {object};
            QString error; const auto bundle = FpgaPacketCompiler().compile(scene, &error);
            QVERIFY2(bundle.document.isValid(), qPrintable(error)); QCOMPARE(bundle.packets.size(), 1);
            QCOMPARE(bundle.packets[0].bytes.toHex(), v["packet"].toString().toLatin1());
            QCOMPARE(bundle.packets[0].payloadSize, 19); QCOMPARE(bundle.packets[0].bytes.size(), 34);
            QVERIFY(bundle.document.memories.isEmpty());
            CompassScaleObject restored; restored.parse(hex, scene.schemas.value("compass_scale"));
            QCOMPARE(testInit("compass_scale", restored.serializeParams()), hex);
            QCOMPARE(restored.courseAngle, ScaleFormat::roundEven(compass.courseAngle * 128) / 128.0);
        }
    }

    void engineScalePythonAndProject() {
        QFile file(QFileInfo(QString::fromUtf8(PROTOCOL_VECTOR_FILE)).absolutePath() + "/engine-vectors.json");
        QVERIFY(file.open(QIODevice::ReadOnly)); const auto vectors = QJsonDocument::fromJson(file.readAll()).array();
        QVERIFY(vectors.size() > 128);
        for (const auto &entry : vectors) {
            const auto v = entry.toObject(); EngineScaleObject engine;
            engine.enabled = v["enable"].toInt(); engine.x = v["x"].toInt(); engine.y = v["y"].toInt();
            engine.engineCount = v["count"].toInt(); engine.caption = v["caption"].toInt();
            for (int i = 0; i < 4; ++i) { engine.engineEnabled[i] = v["enabled"].toArray()[i].toBool(); engine.values[i] = v["values"].toArray()[i].toDouble(); }
            const auto word = testInit("engine_scale", engine.serializeParams());
            QCOMPARE(word.toLower(), v["payload"].toString());
            FpgaHardwareScene scene; scene.width = 640; scene.height = 480;
            scene.schemas.insert("engine_scale", FpgaSchemaRegistry::instance()->buildSchema("engine_scale"));
            scene.objects.append({"engine_scale", {word}, v["param_id"].toInt(), -1});
            QString error; const auto bundle = FpgaPacketCompiler().compile(scene, &error);
            QVERIFY2(error.isEmpty(), qPrintable(error)); QCOMPARE(bundle.packets.size(), 1);
            QCOMPARE(bundle.packets[0].bytes.toHex(), v["packet"].toString().toLatin1());
            EngineScaleObject restored; restored.parse(word, scene.schemas["engine_scale"]);
            QCOMPARE(testInit("engine_scale", restored.serializeParams()), word);
        }
        auto *p = ProjectManager::instance(); QTemporaryDir temp; QString error;
        QVERIFY(p->createNewProject("Engine", 1920, 1080, Qt::black)); QVERIFY(p->addObject("engine_scale") >= 0);
        auto engine = qSharedPointerDynamicCast<EngineScaleObject>(p->getObjectAt(0)); QVERIFY(engine);
        QCOMPARE(engine->getBoundingRect().center(), QPointF(960, 540));
        QVERIFY(p->setObjectProperty(engine.data(), "Двигатель 1: Тяга (%)", "50"));
        QVERIFY(p->undo()); QVERIFY(p->redo()); engine = qSharedPointerDynamicCast<EngineScaleObject>(p->getObjectAt(0));
        const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(bundle.document.memories.isEmpty()); QCOMPARE(bundle.document.objects[0].iparams.size(), 1);
        const auto config = FpgaPipelineConfig::fromScene(bundle.document, &error); QCOMPARE(config.stages[0].type, 10);
        QCOMPARE(config.stages[0].parameterCount, 1); QCOMPARE(config.stages[0].ramId, 0);
        FpgaSimulator sim; sim.loadBundle(bundle); QImage editor(1920, 1080, QImage::Format_ARGB32); editor.fill(Qt::black);
        { QPainter painter(&editor); engine->draw(painter); } QCOMPARE(sim.renderFrame(), editor);
        QVERIFY(editor.save(QCoreApplication::applicationDirPath() + "/engine-scale.png"));
        const auto properties = engine->getProperties(); QVERIFY(p->saveToFile(temp.filePath("engine.xml")));
        QVERIFY2(p->loadFromFile(temp.filePath("engine.xml")), qPrintable(p->lastErrorMessage()));
        QCOMPARE(p->getObjectAt(0)->getProperties(), properties);
        QCOMPARE(FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)), FpgaUartTransport::sceneBytes(bundle));
        for (int offset : {31, 46, 87, 118, 149}) {
            auto invalid = p->buildCompiledFpgaXml(); auto init = invalid.documentElement().firstChildElement("objects").firstChildElement("engine_scale").firstChildElement("init");
            QString hex = init.text(); BitParser::inject(hex, offset, 1, 1); init.firstChild().setNodeValue(hex);
            QVERIFY(!FpgaSchemaRegistry::instance()->validateXml(invalid, &error));
        }
        QVERIFY(!engine->setObjectProperty("Двигатель 1: Тяга (%)", "nan"));
        QVERIFY(!engine->setObjectProperty("Двигатель 1: Тяга (%)", "101"));
        QVERIFY(!engine->setObjectProperty("Количество двигателей", "5"));
        QCOMPARE(FpgaSchemaRegistry::instance()->creationShortcut("engine_scale"), QString("Alt+0"));
        QCOMPARE(FpgaSchemaRegistry::instance()->creationShortcut("text"), QString("Alt+9"));
        QCOMPARE(FpgaSchemaRegistry::instance()->creationShortcut("compass_scale"), QString("Alt+6"));
        MainWindow window; bool foundEngine = false;
        for (auto *action : window.findChildren<QAction *>()) if (action->text() == "Шкала тяги") {
            foundEngine = true; QCOMPARE(action->shortcut(), QKeySequence("Alt+0"));
        }
        QVERIFY(foundEngine);
    }

    void staticSharedPackingAndDialog() {
        StaticImageDocument document; document.size = QSize(80, 8); document.nextId = 11;
        for (int i = 0; i < 10; ++i) {
            StaticImageRegion r; r.id = i + 1; r.name = QString("Часть %1").arg(i + 1); r.rect = QRect(i * 8, 0, 8, 8);
            r.masks.append({r.rect, QColor(i * 20, 120, 80), QByteArray(64, 7), true}); document.regions.append(r);
        }
        document.originalCells = document.cells(); QString error; QVERIFY(document.validate(&error));
        document.packingMode = StaticImageDocument::Compact;
        QCOMPARE(document.packing().groups.size(), 2); QVERIFY(document.hardwareErrors().isEmpty());
        document.regions[8].excluded = true; document.regions[9].excluded = true;
        QCOMPARE(document.initCount(), 8); QCOMPARE(document.packing().groups.size(), 1);
        OptimizedStaticImageObject optimized; optimized.document = document;
        const auto groups = optimized.hardwareGroups(); QCOMPARE(groups.size(), 1); QCOMPARE(groups[0]->states.size(), 8);
        for (int i = 0; i < 8; ++i) QCOMPARE(groups[0]->states[i].addr, i * 64);
        auto *p = ProjectManager::instance(); QTemporaryDir temp;
        QVERIFY(p->createNewProject("Packing", 100, 40, Qt::black)); QVERIFY(p->addObject("staticgroup") >= 0);
        QVERIFY2(p->applyStaticImageDocument(0, document, &error), qPrintable(error));
        const auto compact = FpgaProjectPacketBuilder::buildCurrentProject(&error); QCOMPARE(compact.document.memories.size(), 1);
        QVERIFY(p->saveToFile(temp.filePath("packing.xml"))); QVERIFY2(p->loadFromFile(temp.filePath("packing.xml")), qPrintable(p->lastErrorMessage()));
        QCOMPARE(FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)), FpgaUartTransport::sceneBytes(compact));
        document.packingMode = StaticImageDocument::PerRegion;
        QVERIFY(p->applyStaticImageDocument(0, document, &error)); const auto separate = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QCOMPARE(separate.document.memories.size(), 8); FpgaSimulator a, b; a.loadBundle(compact); b.loadBundle(separate); QCOMPARE(a.renderFrame(), b.renderFrame());
        StaticPackingDialog dialog(document); dialog.show(); QTest::qWait(10);
        QCOMPARE(dialog.findChildren<QCheckBox *>().size(), 2);
        QVERIFY(!dialog.findChild<QTableWidget *>());
        QCOMPARE(dialog.findChildren<QLabel *>("StaticPackingTitle").size(), 2);
        QVERIFY(dialog.height() < 380);
        auto *perRegion = dialog.findChild<QCheckBox *>("StaticPackingChoice0"); QVERIFY(perRegion); perRegion->click();
        QCOMPARE(dialog.selectedDocument().packing().groups.size(), 8);
        dialog.findChild<QCheckBox *>("StaticPackingChoice1")->click(); QCOMPARE(dialog.selectedDocument().packing().groups.size(), 1);
        QVERIFY(dialog.grab().save(QCoreApplication::applicationDirPath() + "/static-packing-dialog.png"));
        auto settings = ApplicationSettings::create(); const auto old = settings.value("fpga/staticGroupPixels");
        const auto restore = qScopeGuard([&] { if (old.isValid()) settings.setValue("fpga/staticGroupPixels", old); else settings.remove("fpga/staticGroupPixels"); });
        settings.setValue("fpga/staticGroupPixels", 128); document.packingMode = StaticImageDocument::Compact;
        QCOMPARE(document.packing().groups.size(), 4); QVERIFY(document.hardwareErrors().isEmpty());
        document.packingCellLimit = 65536; document.packingInitLimit = 8;
        QCOMPARE(document.packing().groups.size(), 1); QVERIFY(!document.hardwareErrors().isEmpty());
    }


    void staticPackingApplicationAndCapacityBoundary() {
        StaticImageDocument boundary; boundary.size = QSize(257, 256); boundary.nextId = 3;
        StaticImageRegion full; full.id = 1; full.name = "Full"; full.rect = QRect(0, 0, 256, 256);
        full.masks.append({full.rect, Qt::white, QByteArray(65536, 7), true});
        StaticImageRegion extra; extra.id = 2; extra.name = "Extra"; extra.rect = QRect(256, 0, 1, 256);
        extra.masks.append({QRect(256, 0, 1, 1), Qt::white, QByteArray(1, 7), true});
        boundary.regions = {full, extra}; boundary.originalCells = 65537; boundary.packingMode = StaticImageDocument::Compact;
        QString error; QVERIFY(boundary.validate(&error)); QCOMPARE(boundary.packing().groups.size(), 2);
        QVERIFY(boundary.hardwareErrors().isEmpty()); boundary.regions[1].excluded = true;
        QCOMPARE(boundary.cells(), qint64(65536)); QCOMPARE(boundary.packing().groups.size(), 1);
        auto *p = ProjectManager::instance(); QVERIFY(p->createNewProject("Apply dialog", 100, 100, Qt::black));
        QVERIFY(p->addObject("staticgroup") >= 0);
        StaticImageEditorPanel editor; editor.resize(1000, 700); editor.show(); editor.setSelectedObjects({0}); editor.beginEditing();
        const auto source = p->getObjectAt(0); auto *apply = editor.findChild<QPushButton *>("StaticApplyEditing"); QVERIFY(apply);
        bool cancelled = false;
        QTimer::singleShot(0, &editor, [&] {
            for (auto *widget : QApplication::topLevelWidgets()) if (widget->objectName() == "StaticPackingDialog") {
                cancelled = true; static_cast<QDialog *>(widget)->reject();
            }
        });
        apply->click(); QVERIFY(cancelled); QVERIFY(editor.editing()); QCOMPARE(p->getObjectAt(0), source);
        bool accepted = false;
        QTimer::singleShot(0, &editor, [&] {
            for (auto *widget : QApplication::topLevelWidgets()) if (widget->objectName() == "StaticPackingDialog") {
                accepted = true; widget->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
            }
        });
        apply->click(); QVERIFY(accepted); QVERIFY(!editor.editing()); QVERIFY(p->getObjectAt(0)->isStaticImageOptimized());
        const auto optimized = qSharedPointerDynamicCast<OptimizedStaticImageObject>(p->getObjectAt(0));
        QCOMPARE(optimized->document.packingMode, int(StaticImageDocument::Compact));
        QCOMPARE(optimized->document.packingCellLimit, 65536); QCOMPARE(optimized->document.packingInitLimit, 8);
        QVERIFY(p->undo()); QCOMPARE(p->getObjectAt(0)->getTypeName(), source->getTypeName()); QVERIFY(!p->getObjectAt(0)->isStaticImageOptimized());
    }

    void mergedStaticHardwarePriorityAndReoptimization() {
        auto *p = ProjectManager::instance(); QString error; QTemporaryDir temp;
        QVERIFY(p->createNewProject("Merge hardware", 64, 40, Qt::black));
        for (int i = 0; i < 2; ++i) {
            QVERIFY(p->addObject("staticgroup") >= 0); auto *group = static_cast<StaticGroupObject *>(p->getObjectAt(0).data());
            QImage mask(16, 16, QImage::Format_ARGB32); mask.fill(i ? Qt::transparent : Qt::white);
            if (i) mask.setPixelColor(2, 2, Qt::white);
            group->states = {{4, 4, 16, 16, 0, i ? Qt::red : Qt::green, true}}; group->maskImages = {mask}; group->groupNumber = 1;
        }
        QVERIFY(p->mergeStaticGroups({0, 1}, &error) >= 0); const auto merged = p->getObjectAt(0);
        const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(error.isEmpty(), qPrintable(error));
        FpgaSimulator simulator; simulator.loadBundle(bundle); QImage editor(64, 40, QImage::Format_ARGB32); editor.fill(Qt::black);
        { QPainter painter(&editor); merged->draw(painter); } QCOMPARE(editor, simulator.renderFrame());
        QCOMPARE(editor.pixelColor(4, 4), QColor(Qt::black)); QCOMPARE(editor.pixelColor(6, 6), QColor(Qt::red));
        auto document = StaticImageDocument::fromObject(*merged); document.packingMode = StaticImageDocument::Compact;
        QVERIFY(p->applyStaticImageDocument(0, document, &error)); QVERIFY(p->addObject("staticgroup") >= 0);
        QVERIFY2(p->mergeStaticGroups({0, 1}, &error) >= 0, qPrintable(error));
        QVERIFY(StaticImageDocument::supports(p->getObjectAt(0).data()));
        QVERIFY(p->undo()); QCOMPARE(p->getObjectCount(), 2); QVERIFY(p->redo()); QCOMPARE(p->getObjectCount(), 1);
    }

    void pipelineTypesMatchProvidedVerilog() {
        QFile file(QFileInfo(QString::fromUtf8(PROTOCOL_VECTOR_FILE)).absolutePath() + "/pipeline-types.json");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto types = QJsonDocument::fromJson(file.readAll()).object(); QCOMPARE(types.size(), 12);
        FpgaPipelineConfig config; config.stages = {{10, 1, 0}}; QVERIFY(config.isValid());
        const auto text = config.systemVerilog();
        for (auto it = types.begin(); it != types.end(); ++it) {
            QCOMPARE(FpgaPipelineConfig::stageTypeName(it.value().toInt()), it.key());
            QVERIFY(text.contains(QString("%1 = %2").arg(it.key()).arg(it.value().toInt()).toUtf8()));
        }
        QVERIFY(!text.contains("TYPE_PITCHSCALE")); QVERIFY(!text.contains("TYPE_BANKSCALE"));
    }
    void compassScaleProjectAndPipeline() {
        auto *p = ProjectManager::instance(); QString error; QTemporaryDir temp;
        QVERIFY(p->createNewProject("Four scales", 640, 480, Qt::black));
        for (const auto &type : {"speed_scale", "pitch_scale", "bank_scale", "compass_scale"}) QVERIFY(p->addObject(type) >= 0);
        auto compass = qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0)); QVERIFY(compass);
        QCOMPARE(compass->positionY, 240.);
        QVERIFY(p->setObjectProperty(compass.data(), "Курс (°)", "360"));
        QVERIFY(p->setObjectProperty(compass.data(), "Цвет шкалы", "#123456"));
        QVERIFY(p->undo()); QCOMPARE(qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0))->color, QColor("#D3D3D3"));
        QVERIFY(p->redo()); compass = qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0));
        compass->moveBy(100, .375);
        const auto properties = compass->getProperties(); const auto before = p->buildCompiledFpgaXml();
        const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(bundle.document.isValid(), qPrintable(error)); QVERIFY(bundle.document.memories.isEmpty());
        QCOMPARE(bundle.packets.size(), 6); QCOMPARE(bundle.document.objects.size(), 4);
        QCOMPARE(bundle.document.objects[0].iparams, qSharedPointerDynamicCast<RibbonScaleObject>(p->getObjectAt(3))->serializeWords());
        const QList<int> starts = {0, 3, 4, 5}, types = {6, 8, 9, 11}, counts = {3, 1, 1, 1};
        const auto config = FpgaPipelineConfig::fromScene(bundle.document, &error);
        QVERIFY2(config.isValid(), qPrintable(error)); QCOMPARE(config.parameterCount(), 6); QCOMPARE(config.stages.size(), 4);
        for (int i = 0; i < 4; ++i) {
            QCOMPARE(bundle.document.objects[i].startParamIndex, starts[i]);
            QCOMPARE(config.stages[i].type, types[i]); QCOMPARE(config.stages[i].parameterCount, counts[i]);
            QCOMPARE(config.stages[i].ramId, 0); QCOMPARE(bundle.document.objects[i].memId, -1);
        }
        QVERIFY(p->exportFpgaConfiguration(temp.filePath("tube_config_pkg.sv"), bundle.document, &error));
        QFile sv(temp.filePath("tube_config_pkg.sv")); QVERIFY(sv.open(QIODevice::ReadOnly)); QCOMPARE(sv.readAll(), config.systemVerilog());
        const auto path = temp.filePath("scales.xml"); QVERIFY(p->saveToFile(path));
        QVERIFY2(p->loadFromFile(path), qPrintable(p->lastErrorMessage()));
        QCOMPARE(p->fpgaConfiguration(), config); QCOMPARE(p->getObjectAt(0)->getProperties(), properties);
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), before.toByteArray());
        QCOMPARE(FpgaUartTransport::sceneBytes(FpgaProjectPacketBuilder::buildCurrentProject(&error)), FpgaUartTransport::sceneBytes(bundle));
        QDomDocument saved; QVERIFY(ProjectXmlFile::read(path, &saved, &error));
        if (saved.firstChild().isProcessingInstruction()) saved.removeChild(saved.firstChild());
        auto metadata = saved.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object");
        QCOMPARE(metadata.attribute("type"), QString("compass_scale"));
        metadata.firstChildElement("parameters").setAttribute("course-angle", "0");
        QVERIFY(ProjectXmlFile::write(temp.filePath("inconsistent.xml"), saved, &error));
        QVERIFY(!p->loadFromFile(temp.filePath("inconsistent.xml")));
        QVERIFY(p->lastErrorMessage().contains("не совпадают"));
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), before.toByteArray());
        metadata.removeChild(metadata.firstChildElement("parameters"));
        QVERIFY(ProjectXmlFile::write(temp.filePath("from-init.xml"), saved, &error));
        QVERIFY2(p->loadFromFile(temp.filePath("from-init.xml")), qPrintable(p->lastErrorMessage()));
        compass = qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0)); QVERIFY(compass);
        QCOMPARE(compass->positionY, 240.); QCOMPARE(compass->courseAngle, 360.); QCOMPARE(compass->color, QColor("#123456"));
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), before.toByteArray());
        QVERIFY(p->loadFromFile(path)); QVERIFY(p->setObjectExportEnabled(0, false));
        QVERIFY(p->saveToFile(temp.filePath("excluded.xml"))); QVERIFY(p->loadFromFile(temp.filePath("excluded.xml")));
        QCOMPARE(p->getObjectAt(0)->getProperties(), properties); QVERIFY(!p->getObjectAt(0)->isExportEnabled());
        QCOMPARE(FpgaProjectPacketBuilder::buildCurrentProject(&error).packets.size(), 5);
    }
    void scaleReservedBitsAndCompassValidation() {
        auto *p = ProjectManager::instance(); QString error;
        QVERIFY(p->createNewProject("Scale validation", 640, 480, Qt::black));
        for (const auto &type : {"pitch_scale", "bank_scale", "compass_scale"}) QVERIFY(p->addObject(type) >= 0);
        auto compass = qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0)); QVERIFY(compass);
        QVERIFY(!compass->canResize()); QVERIFY(!compass->supportsRotationHandle());
        QCOMPARE(compass->getProperties().size(), 4);
        for (const auto &invalid : QList<QPair<QString, QString>>{{"Координата Y", "-1"}, {"Координата Y", "4096"},
            {"Курс (°)", "512"}, {"Курс (°)", "-512.1"}, {"Курс (°)", "nan"},
            {"Цвет шкалы", "bad-color"}, {"Цвет шкалы", "#80123456"}, {"Включен", "неизвестно"}}) {
            const auto params = compass->serializeParams();
            QVERIFY(!compass->setObjectProperty(invalid.first, invalid.second)); QCOMPARE(compass->serializeParams(), params);
        }
        QVERIFY(p->setObjectProperty(compass.data(), "Координата Y", "0"));
        QVERIFY(compass->getBoundingRect().top() < 0); // Знаковая геометрия при Y = 0.
        compass->moveBy(200, 15); CanvasGeometry::keepInside(compass.data(), 640, 480);
        QCOMPARE(compass->positionY, 15.); QCOMPARE(compass->getBoundingRect().left(), 0.);
        ViewportPanel viewport; viewport.setSelectedIndexes({0}); QTest::keyClick(&viewport, Qt::Key_Right);
        QCOMPARE(compass->positionY, 15.); QTest::keyClick(&viewport, Qt::Key_Down); QCOMPARE(compass->positionY, 16.);
        const auto baseline = p->buildCompiledFpgaXml();
        const QMap<QString, QList<int>> reserved = {{"pitch_scale", {58, 89, 90, 121, 149}},
            {"bank_scale", {1, 26, 41, 119, 149}}, {"compass_scale", {1, 55, 86, 87, 118, 149}}};
        for (auto it = reserved.cbegin(); it != reserved.cend(); ++it) for (int bit : it.value()) {
            auto invalid = baseline.cloneNode(true).toDocument();
            auto init = invalid.documentElement().firstChildElement("objects").firstChildElement(it.key()).firstChildElement("init");
            auto hex = init.text(); BitParser::inject(hex, bit, 1, 1); init.firstChild().setNodeValue(hex);
            QVERIFY2(!FpgaSchemaRegistry::instance()->validateXml(invalid, &error), qPrintable(it.key() + QString::number(bit)));
        }
        for (bool data : {false, true}) {
            auto invalid = baseline.cloneNode(true).toDocument();
            auto object = invalid.documentElement().firstChildElement("objects").firstChildElement("compass_scale");
            object.appendChild(data ? invalid.createElement("data") : object.firstChildElement("init").cloneNode(true));
            QVERIFY(!FpgaSchemaRegistry::instance()->validateXml(invalid, &error));
        }
        compass->courseAngle = 512;
        QVERIFY(!FpgaProjectPacketBuilder::buildCurrentProject(&error).document.isValid());
    }
    void compassScalePreviewAndUart() {
        auto *p = ProjectManager::instance(); QString error; const QColor background("#303840");
        QVERIFY(p->createNewProject("Compass preview", 640, 480, background)); QVERIFY(p->addObject("compass_scale") >= 0);
        auto compass = qSharedPointerDynamicCast<CompassScaleObject>(p->getObjectAt(0)); QVERIFY(compass);
        QImage contact(640 * 2, 480 * 2, QImage::Format_ARGB32); contact.fill(background); int cell = 0;
        QImage zero;
        for (double angle : {0., 359.9921875, 256., -512., 360., -360., 511.9921875}) {
            QVERIFY(p->setObjectProperty(compass.data(), "Курс (°)", QString::number(angle, 'g', 12)));
            const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(bundle.document.isValid(), qPrintable(error));
            FpgaSimulator sim; sim.loadBundle(bundle);
            QImage editor(640, 480, QImage::Format_ARGB32); editor.fill(background);
            { QPainter painter(&editor); compass->draw(painter); }
            QCOMPARE(sim.renderFrame(), editor); QCOMPARE(editor.pixelColor(320, 240), compass->color);
            if (angle == 0) zero = editor;
            if (angle == 360 || angle == -360) QCOMPARE(editor, zero);
            if (cell < 4) { QPainter painter(&contact); painter.drawImage((cell % 2) * 640, (cell / 2) * 480, editor); ++cell; }
        }
        QVERIFY(contact.save(QCoreApplication::applicationDirPath() + "/compass-scales.png"));
        ObjectPropertiesPanel properties; properties.showProperties(compass); properties.resize(360, 420); properties.show();
        QTest::qWait(5); QVERIFY(properties.grab().save(QCoreApplication::applicationDirPath() + "/compass-properties.png"));
        const auto original = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        const auto config = FpgaPipelineConfig::fromScene(original.document);
        QVERIFY(p->setObjectProperty(compass.data(), "Курс (°)", "300"));
        const auto edited = FpgaProjectPacketBuilder::buildCurrentProject(&error, &original.document);
        QVERIFY2(edited.document.isValid(), qPrintable(error)); QCOMPARE(FpgaPipelineConfig::fromScene(edited.document), config);
#ifdef Q_OS_UNIX
        PtyCapture capture; QVERIFY(capture.master >= 0);
        FpgaUartTransport transport; QSignalSpy setup(&transport, &FpgaUartTransport::setupComplete);
        FpgaUartConfig uart; uart.portName = QString::fromLocal8Bit(capture.name); uart.loadBaudRate = 57600;
        QVERIFY(transport.startStreaming(original, uart, &error)); QTRY_COMPARE_WITH_TIMEOUT(setup.size(), 1, 3000);
        const auto initial = QByteArray(1, char(0)) + FpgaUartTransport::sceneBytes(original);
        QTRY_COMPARE_WITH_TIMEOUT(capture.data(), initial, 1000);
        transport.updateScene(edited);
        const auto expected = initial + edited.packets[0].bytes;
        QTRY_COMPARE_WITH_TIMEOUT(capture.data(), expected, 1000);
        transport.updateScene(edited); QTest::qWait(30); QCOMPARE(capture.data(), expected);
#endif
    }
    void ribbonScalePlaceholderPackets() {
        // Проверяем все шесть присланных кадров, включая FCS. В двух сценах
        // на ID 27 попадают соответственно первая и вторая шкалы.
        const QList<QByteArray> reference = {
            QByteArray::fromHex("5341494e001c03001b0013000001ff0074666600164ccd08c00dc011849f5c3107b0"),
            QByteArray::fromHex("5341494e001c03001c001300043700041400042800001f40000000000c073237026a"),
            QByteArray::fromHex("5341494e001c03001d00130000000000000000000000107000106e00106c2e6f02f4")
        };
        for (bool first : {true, false}) {
            FpgaCompiledDocument doc; doc.width=640; doc.height=480;
            doc.schemas.insert("RibonScale",FpgaSchemaRegistry::instance()->buildSchema("RibonScale"));
            doc.schemas.insert("rectangle",FpgaSchemaRegistry::instance()->buildSchema("rectangle"));
            FpgaCompiledObject rectangle; rectangle.type="rectangle"; rectangle.iparams={QString(38,'0')};
            for (int i=0; i<(first ? 27 : 24); ++i) doc.objects.append(rectangle);
            FpgaCompiledObject scale; scale.type="RibonScale"; scale.iparams={QString(38,'0')};
            doc.objects.append(scale); // Старый XML с одним init также получает заглушку.
            scale.iparams=QStringList(3,QString(38,'0')); doc.objects.append(scale);
            doc.objects.append(rectangle);
            QString error;
            const auto scene=FpgaSceneCompiler().compile(doc,&error); QVERIFY2(scene.isValid(),qPrintable(error));
            const auto bundle=FpgaPacketCompiler().compile(scene,&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
            QCOMPARE(bundle.packets.size(),first ? 34 : 31);
            for (int i=0; i<bundle.packets.size(); ++i) {
                QCOMPARE(bundle.packets[i].type,FpgaPacketType::Parameter);
                QCOMPARE(bundle.packets[i].objId,i);
            }
            for (int i=0; i<3; ++i) {
                auto expected=reference[i];
                if (!first && i==0)
                    expected=QByteArray::fromHex("5341494e001c03001b0013000001ff0074666600164ccd08c00dc011849e5c3007af");
                QCOMPARE(bundle.packets[27+i].bytes,expected);
            }
            const auto config=FpgaPipelineConfig::fromScene(scene,&error); QVERIFY2(config.isValid(),qPrintable(error));
            QCOMPARE(config.parameterCount(),bundle.packets.size());
            int scales=0;
            for (const auto &stage:config.stages) if (stage.type==6) { ++scales; QCOMPARE(stage.parameterCount,3); QCOMPARE(stage.ramId,0); }
            QCOMPARE(scales,2);
            FpgaSimulator sim; sim.loadBundle(bundle);
            QImage background(640,480,QImage::Format_ARGB32); background.fill(Qt::black);
            QCOMPARE(sim.renderFrame(),background);
        }
    }
    void ribbonScalePlaceholderProjectRoundTrip() {
        auto *p=ProjectManager::instance(); QTemporaryDir temp; QString error;
        QVERIFY(p->createNewProject("Scale placeholders",640,480,Qt::black));
        for (int i=0; i<3; ++i) QVERIFY(p->addObject("RibonScale")>=0);
        QList<QList<QPair<QString,QString>>> properties;
        QList<QRectF> bounds;
        for (int i=0; i<3; ++i) {
            auto *scale=dynamic_cast<RibbonScaleObject *>(p->getObjectAt(i).data()); QVERIFY(scale);
            scale->left=25.125+i*60; scale->right=scale->left+45.625;
            scale->top=8.25+i; scale->bottom=188.875+i; scale->yStart=25.5+i;
            scale->lineWidth=i+1; scale->period=17+i; scale->color=QColor(20+i,40+i,60+i); scale->enabled=false;
            properties.append(scale->getProperties());
            bounds.append(scale->getBoundingRect());
        }
        // Исключённая из экспорта шкала не должна забирать признак первой.
        QVERIFY(p->setObjectExportEnabled(2,false));
        auto dom=p->buildCompiledFpgaXml();
        auto compiled=FpgaCompiledDocument::fromDomDocument(dom,&error); QVERIFY2(compiled.isValid(),qPrintable(error));
        QCOMPARE(compiled.objects.size(),2);
        QCOMPARE(compiled.objects[0].iparams,FpgaScalePlaceholder::parameters(true));
        QCOMPARE(compiled.objects[1].iparams,FpgaScalePlaceholder::parameters(false));
        const auto scene=FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(scene.document.isValid(),qPrintable(error));
        QCOMPARE(scene.document.objects[0].startParamIndex,0); QCOMPARE(scene.document.objects[1].startParamIndex,3);
        const auto path=temp.filePath("scales.xml"); QVERIFY2(p->saveToFile(path),qPrintable(p->lastErrorMessage()));
        QDomDocument saved; QVERIFY2(ProjectXmlFile::read(path,&saved,&error),qPrintable(error));
        auto object=saved.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object");
        for (; !object.isNull(); object=object.nextSiblingElement("object")) QVERIFY(!object.firstChildElement("parameters").isNull());
        QVERIFY2(p->loadFromFile(path),qPrintable(p->lastErrorMessage()));
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(),dom.toByteArray());
        for (int i=0; i<3; ++i) {
            QCOMPARE(p->getObjectAt(i)->getProperties(),properties[i]);
            QCOMPARE(p->getObjectAt(i)->getBoundingRect(),bounds[i]);
            QCOMPARE(p->getObjectAt(i)->isExportEnabled(),i!=2);
        }

        // Без геометрии заглушка не должна незаметно превращаться в другую шкалу.
        object=saved.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object");
        object.removeChild(object.firstChildElement("parameters"));
        if (saved.firstChild().isProcessingInstruction()) saved.removeChild(saved.firstChild());
        QVERIFY(ProjectXmlFile::write(path,saved,&error)); QVERIFY(!p->loadFromFile(path));
        QVERIFY(p->lastErrorMessage().contains("параметры редактора"));
        QCOMPARE(p->getObjectAt(0)->getBoundingRect(),bounds[0]);

        // Старый односоставный XML без резервной геометрии продолжает открываться.
        QVERIFY(p->createNewProject("Legacy scale",640,480,Qt::black)); QVERIFY(p->addObject("RibonScale")>=0);
        const auto original=p->getObjectAt(0)->getProperties();
        const auto legacy=testInit("RibonScale",p->getObjectAt(0)->serializeParams());
        QVERIFY(p->saveToFile(path)); QVERIFY(ProjectXmlFile::read(path,&saved,&error));
        auto scale=saved.documentElement().firstChildElement("objects").firstChildElement("RibonScale");
        while (!scale.firstChild().isNull()) scale.removeChild(scale.firstChild());
        auto init=saved.createElement("init"); init.appendChild(saved.createTextNode(legacy)); scale.appendChild(init);
        object=saved.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object");
        object.removeChild(object.firstChildElement("parameters"));
        // ProjectXmlFile сам добавляет декларацию кодировки перед DOM.
        if (saved.firstChild().isProcessingInstruction()) saved.removeChild(saved.firstChild());
        QVERIFY(ProjectXmlFile::write(path,saved,&error)); QVERIFY2(p->loadFromFile(path),qPrintable(p->lastErrorMessage()));
        QCOMPARE(p->getObjectAt(0)->getProperties(),original);
        QCOMPARE(FpgaCompiledDocument::fromDomDocument(p->buildCompiledFpgaXml(),&error).objects[0].iparams,FpgaScalePlaceholder::parameters(true));
    }
    void speedScaleNewPythonPackets() {
        QFile file(QFileInfo(QString::fromUtf8(PROTOCOL_VECTOR_FILE)).absolutePath() + "/speed-vectors.json");
        QVERIFY2(file.open(QIODevice::ReadOnly), "Run packet_reference to generate speed-scale vectors.");
        const auto vectors = QJsonDocument::fromJson(file.readAll()).array();
        QVERIFY(vectors.size() > 200);
        for (const auto &entry : vectors) {
            const auto v = entry.toObject(), parameters = v["parameters"].toObject();
            RibbonScaleObject scale; scale.hardwareParameters = true;
            for (auto it = parameters.begin(); it != parameters.end(); ++it) scale.speed[it.key()] = it.value().toDouble();
            scale.enabled = parameters["enable"].toInt();
            QVERIFY(scale.hasValidParameters());
            QStringList expected;
            for (const auto &word : v["words"].toArray()) expected.append(word.toString().toUpper());
            QCOMPARE(scale.serializeWords(), expected);
            RibbonScaleObject restored; QVERIFY(restored.parseWords(expected));
            QCOMPARE(restored.serializeWords(), expected);
            QCOMPARE(scale.clone()->serializeParams(), scale.serializeParams());
            FpgaHardwareScene scene; scene.width = 1920; scene.height = 1080;
            scene.schemas.insert("speed_scale", FpgaSchemaRegistry::instance()->buildSchema("speed_scale"));
            FpgaHardwareObject object; object.type = "speed_scale"; object.iparams = expected;
            object.startParamIndex = v["param_id"].toInt(); scene.objects = {object};
            QString error; const auto bundle = FpgaPacketCompiler().compile(scene, &error);
            QVERIFY2(bundle.document.isValid(), qPrintable(error)); QCOMPARE(bundle.packets.size(), 3);
            const auto packets = v["packets"].toArray();
            for (int i = 0; i < 3; ++i) {
                QCOMPARE(bundle.packets[i].payloadSize, 19);
                QCOMPARE(bundle.packets[i].objId, object.startParamIndex + i);
                QCOMPARE(bundle.packets[i].bytes.toHex(), packets[i].toString().toLatin1());
            }
        }
    }
    void speedScaleEditingAndRoundTrip() {
        auto *p = ProjectManager::instance(); QTemporaryDir temp; QString error;
        QVERIFY(p->createNewProject("Configured speed", 1920, 1080, Qt::black));
        QVERIFY(p->addObject("speed_scale") >= 0);
        auto scale = qSharedPointerDynamicCast<RibbonScaleObject>(p->getObjectAt(0));
        QVERIFY(scale && scale->hardwareParameters); QVERIFY(!scale->canResize());
        for (const auto &f : SpeedScaleFormat::fields()) {
            const QString text = f.choices.isEmpty() ? QString::number(f.initial, 'g', 12) : f.choices.value(int(f.initial));
            QVERIFY2(p->setObjectProperty(scale.data(), f.title, text), qPrintable(f.title));
        }
        QVERIFY(p->setObjectProperty(scale.data(), "Текущая скорость (км/ч)", "450.125"));
        const auto changed = scale->serializeWords();
        QVERIFY(p->undo()); QVERIFY(p->redo());
        scale = qSharedPointerDynamicCast<RibbonScaleObject>(p->getObjectAt(0));
        QCOMPARE(scale->serializeWords(), changed);
        const auto props = scale->getProperties();
        const auto xml = p->buildCompiledFpgaXml();
        const auto compiled = FpgaCompiledDocument::fromDomDocument(xml, &error);
        QVERIFY2(compiled.isValid(), qPrintable(error)); QCOMPARE(compiled.objects[0].iparams, changed);
        QVERIFY(compiled.objects[0].data.isEmpty());
        const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(bundle.document.isValid(), qPrintable(error)); QVERIFY(bundle.document.memories.isEmpty());
        FpgaSimulator sim; sim.loadBundle(bundle);
        QImage preview(1920, 1080, QImage::Format_ARGB32); preview.fill(Qt::black);
        { QPainter painter(&preview); scale->draw(painter); }
        QCOMPARE(sim.renderFrame(), preview);
        const auto path = temp.filePath("speed.xml");
        QVERIFY(p->saveToFile(path)); QVERIFY2(p->loadFromFile(path), qPrintable(p->lastErrorMessage()));
        QCOMPARE(p->getObjectAt(0)->getProperties(), props);
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), xml.toByteArray());
        // Три init достаточны для восстановления без дублирующих параметров редактора.
        QDomDocument saved; QVERIFY(ProjectXmlFile::read(path, &saved, &error));
        auto object = saved.documentElement().firstChildElement("editor").firstChildElement("scene").firstChildElement("object");
        object.removeChild(object.firstChildElement("parameters"));
        if (saved.firstChild().isProcessingInstruction()) saved.removeChild(saved.firstChild());
        QVERIFY(ProjectXmlFile::write(path, saved, &error)); QVERIFY2(p->loadFromFile(path), qPrintable(p->lastErrorMessage()));
        scale = qSharedPointerDynamicCast<RibbonScaleObject>(p->getObjectAt(0)); QCOMPARE(scale->serializeWords(), changed);
        for (const auto &bad : QList<QPair<QString, QString>>{{"X", "1820"}, {"Y", "618"}, {"K", "0"}, {"K", "nan"},
                 {"V0 (км/ч)", "65536"}, {"Текущая скорость (км/ч)", "1800.1"}, {"Альфа (0…255)", "1.5"}}) {
            QVERIFY(!scale->setObjectProperty(bad.first, bad.second)); QCOMPARE(scale->serializeWords(), changed);
        }
        for (int bit : {55, 129, 149, 165, 215, 219, 239, 407, 449}) {
            auto invalid = changed; BitParser::inject(invalid[bit / 150], bit % 150, 1, 1);
            RibbonScaleObject bad; QVERIFY(!bad.parseWords(invalid));
        }
        // Переход старой шкалы на актуальные параметры доступен явно и отменяется.
        QVERIFY(p->addObject("RibonScale") >= 0);
        scale = qSharedPointerDynamicCast<RibbonScaleObject>(p->getObjectAt(0)); QVERIFY(!scale->hardwareParameters);
        QVERIFY(p->setObjectProperty(scale.data(), "Настройка шкалы", "По Python (450 бит)"));
        QVERIFY(p->undo()); QVERIFY(!qSharedPointerDynamicCast<RibbonScaleObject>(p->getObjectAt(0))->hardwareParameters);
        QVERIFY(p->redo()); QVERIFY(qSharedPointerDynamicCast<RibbonScaleObject>(p->getObjectAt(0))->hardwareParameters);
        QVERIFY(p->saveToFile(path)); QVERIFY2(p->loadFromFile(path), qPrintable(p->lastErrorMessage()));
    }
    void objectListSortingPreservesScene() {
        auto settings = ApplicationSettings::create();
        settings.remove("objectList/sort"); settings.remove("objectList/descending");
        const auto reset = qScopeGuard([] { auto s = ApplicationSettings::create(); s.remove("objectList/sort"); s.remove("objectList/descending"); });
        auto *p = ProjectManager::instance(); QVERIFY(p->createNewProject("Sort", 640, 480, Qt::black));
        for (int i = 0; i < 12; ++i) QVERIFY(p->addObject(i % 2 ? "rectangle" : "dashline") >= 0);
        const auto originalObjects = p->getObjects(); const auto originalXml = p->buildCompiledFpgaXml().toByteArray();
        ObjectListPanel panel; panel.refreshList(); panel.selectRows({0, 3});
        auto *sort = panel.findChild<QComboBox *>("ObjectListSortCombo"); QVERIFY(sort);
        auto *direction = panel.findChild<QToolButton *>("ObjectListSortDirection"); QVERIFY(direction);
        auto *list = panel.findChild<QListWidget *>("ObjectListWidget"); QVERIFY(list);
        const QStringList modes{"Порядок сцены", "По имени", "По типу", "По слою",
                                "По видимости", "По блокировке", "По экспорту"};
        QCOMPARE(sort->count(), modes.size());
        for (int i = 0; i < modes.size(); ++i) QCOMPARE(sort->itemText(i), modes[i]);
        panel.resize(360, 340); panel.show();
        ObjectPropertiesPanel properties; properties.resize(360, 480);
        properties.showSelectedObjects({0}); properties.show(); QTest::qWait(5);
        auto *layer = properties.findChild<QComboBox *>("ObjectLayerCombo"); QVERIFY(layer);
        QCOMPARE(sort->height(), layer->height());
        QCOMPARE(direction->height(), layer->height());
        panel.grab().save(QCoreApplication::applicationDirPath() + "/object-list-sort.png");
        QSignalSpy selection(&panel, &ObjectListPanel::selectionChanged);
        for (int mode = 0; mode < sort->count(); ++mode) for (bool reverse : {false, true}) {
            sort->setCurrentIndex(mode); direction->setChecked(reverse);
            QCOMPARE(p->getObjects(), originalObjects); QCOMPARE(p->buildCompiledFpgaXml().toByteArray(), originalXml);
            QCOMPARE(list->selectedItems().size(), 2); QCOMPARE(selection.size(), 0);
            QCOMPARE(list->dragEnabled(), mode == 0 && !reverse);
            QSet<int> selected;
            for (auto *item : list->selectedItems()) selected.insert(item->data(Qt::UserRole + 1).toInt());
            QCOMPARE(selected, QSet<int>({0, 3}));
        }
        sort->setCurrentIndex(1); direction->setChecked(false);
        for (int row = 0; row < 12; ++row) QCOMPARE(list->item(row)->data(Qt::UserRole + 1).toInt(), 11 - row);
        ObjectListPanel restored; QCOMPARE(restored.findChild<QComboBox *>("ObjectListSortCombo")->currentIndex(), 1);
        QVERIFY(p->renameObject(0, "Датчик 10"));
        QVERIFY(p->renameObject(3, "Датчик 2"));
        QVERIFY(p->renameObject(1, "Датчик 1"));
        panel.refreshList();
        auto indexAt = [list](int row) { return list->item(row)->data(Qt::UserRole + 1).toInt(); };
        QCOMPARE(indexAt(9), 1); QCOMPARE(indexAt(10), 3); QCOMPARE(indexAt(11), 0);
        direction->setChecked(true);
        QCOMPARE(indexAt(0), 0); QCOMPARE(indexAt(1), 3); QCOMPARE(indexAt(2), 1);
        direction->setChecked(false);
        QVERIFY(p->groupObjects({0, 3}) >= 0); panel.refreshList();
        for (int mode = 0; mode < sort->count(); ++mode) {
            sort->setCurrentIndex(mode);
            int header = -1;
            for (int row = 0; row < list->count(); ++row) if (list->item(row)->data(Qt::UserRole).toInt() == 1) header = row;
            QVERIFY(header >= 0 && header + 2 < list->count());
            QSet<int> members{list->item(header + 1)->data(Qt::UserRole + 1).toInt(), list->item(header + 2)->data(Qt::UserRole + 1).toInt()};
            QCOMPARE(members, QSet<int>({0, 3}));
            if (sort->currentText() == "По имени") QCOMPARE(indexAt(header + 1), 3);
        }
    }
    void objectListSortedShortcuts() {
        auto settings = ApplicationSettings::create();
        const auto reset = qScopeGuard([&] { settings.remove("objectList/sort"); settings.remove("objectList/descending"); });
        auto *p = ProjectManager::instance(); QVERIFY(p->createNewProject("Sort", 640, 480, Qt::black));
        QCOMPARE(p->addObject("rectangle"), 0);
        QCOMPARE(p->addObject("dashline"), 0);
        ObjectListPanel panel; panel.resize(360, 240); panel.refreshList();
        connect(p, &ProjectManager::projectChanged, &panel, &ObjectListPanel::refreshList);
        panel.show(); panel.activateWindow(); QTest::qWait(5);
        auto *sort = panel.findChild<QComboBox *>("ObjectListSortCombo"); QVERIFY(sort);
        auto *list = panel.findChild<QListWidget *>("ObjectListWidget"); QVERIFY(list);
        const struct { const char *mode, *shortcut; int row; } cases[] = {
            {"По видимости", "Ctrl+Shift+H", 1}, {"По блокировке", "Ctrl+L", 0}, {"По экспорту", "Ctrl+E", 1}
        };
        for (const auto &c : cases) {
            sort->setCurrentText(c.mode);
            list->setCurrentRow(c.row); list->setFocus();
            QTest::keySequence(list, QKeySequence(c.shortcut));
            QCOMPARE(list->currentRow(), 1 - c.row);
            QCOMPARE(list->currentItem()->data(Qt::UserRole + 1).toInt(), c.row);
            QTest::keySequence(list, QKeySequence(c.shortcut));
            QCOMPARE(list->currentRow(), c.row);
            for (const auto &object : p->getObjects())
                QVERIFY(object->isViewVisible() && !object->isSelectionLocked() && object->isExportEnabled());
        }
    }
    void objectListSavedSorting() {
        auto settings = ApplicationSettings::create();
        const auto reset = qScopeGuard([&] { settings.remove("objectList/sort"); settings.remove("objectList/descending"); });
        const QStringList legacyModes{"Порядок сцены", "По имени", "По имени", "По типу", "По слою",
                                      {}, {}, {}, {}, {}, "По видимости", "По блокировке", "По экспорту"};
        for (int mode = 0; mode < legacyModes.size(); ++mode) {
            settings.setValue("objectList/sort", mode);
            settings.setValue("objectList/descending", true);
            ObjectListPanel panel; panel.refreshList();
            auto *sort = panel.findChild<QComboBox *>("ObjectListSortCombo"); QVERIFY(sort);
            auto *direction = panel.findChild<QToolButton *>("ObjectListSortDirection"); QVERIFY(direction);
            const bool removed = legacyModes[mode].isEmpty();
            QCOMPARE(sort->currentText(), removed ? QString("Порядок сцены") : legacyModes[mode]);
            QCOMPARE(direction->isChecked(), !removed);
        }
    }
    void pipelineConfigMatchesPackets() {
        FpgaHardwareScene scene; scene.width=320; scene.height=240;
        scene.schemas.insert("rotationobject",FpgaSchemaRegistry::instance()->buildSchema("rotationobject"));
        scene.memories={{FpgaMemoryKind::StaticMask,"777"},{FpgaMemoryKind::RotationTiles,"7777"}};
        FpgaHardwareObject rectangle; rectangle.type="rectangle"; rectangle.iparams={testInit("rectangle",{{"enb",1},{"w",4},{"h",4}})};
        FpgaHardwareObject group; group.type="staticgroup"; group.startParamIndex=1; group.memId=0;
        for(int i=0;i<3;++i) group.iparams.append(testInit("staticgroup",{{"enb",1},{"w",1},{"h",1},{"addr",quint32(i)}}));
        FpgaHardwareObject rotation; rotation.type="rotationobject"; rotation.startParamIndex=4; rotation.memId=1;
        rotation.iparams={testInit("rotationobject",{{"enb",1},{"right",2},{"bottom",2},{"sq",1},{"cos",65536}})};
        FpgaHardwareObject view; view.type="layer3d"; view.iparams={QString(38,'0')};
        scene.objects={view,rectangle,group,rotation};
        QString error; const auto config=FpgaPipelineConfig::fromScene(scene,&error); QVERIFY2(config.isValid(),qPrintable(error));
        QCOMPARE(config.stages.size(),3); QCOMPARE(config.parameterCount(),5);
        const QList<int> types={0,2,1},counts={1,3,1},banks={0,0,1};
        for(int i=0;i<3;++i) { QCOMPARE(config.stages[i].type,types[i]); QCOMPARE(config.stages[i].parameterCount,counts[i]); QCOMPARE(config.stages[i].ramId,banks[i]); }
        const QString sv=QString::fromUtf8(config.systemVerilog());
        QVERIFY(sv.startsWith("package tube_config_pkg;")); QVERIFY(sv.endsWith("endpackage\n"));
        QVERIFY(sv.contains("N_STAGES = 3;")); QVERIFY(sv.contains("PARAM_ARRAY_SIZE = 200;"));
        auto values=[&](const QString &name) {
            auto body=sv.section(name+" [0:N_STAGES-1] = '{",1).section("};",0,0);
            body.remove(QRegularExpression("//[^\n]*")); QStringList result;
            for(const auto &v:body.split(',',Qt::SkipEmptyParts)) result.append(v.trimmed());
            return result;
        };
        QCOMPARE(values("STAGE_TYPE"),(QStringList{"TYPE_RECTANGLE","TYPE_STATICGROUP","TYPE_ROTATIONOBJECT"}));
        QCOMPARE(values("STAGE_PARAM_COUNT"),(QStringList{"1","3","1"}));
        QCOMPARE(values("STAGE_RAMID"),(QStringList{"0","0","1"}));
        for(int i=0;i<8;++i) QVERIFY(sv.contains(FpgaPipelineConfig::stageTypeName(i)+" = "+QString::number(i)));
        const auto bundle=FpgaPacketCompiler().compile(scene,&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
        int parameter=0; QSet<int> memory;
        for(const auto &packet:bundle.packets) {
            if(packet.type==FpgaPacketType::Parameter) QCOMPARE(packet.objId,parameter++);
            if(packet.type==FpgaPacketType::StaticMemory || packet.type==FpgaPacketType::RotationMemory) memory.insert(packet.memId);
        }
        QCOMPARE(parameter,config.parameterCount()); QCOMPARE(memory,(QSet<int>{0,1}));
        scene.objects.last().iparams.append(rotation.iparams.first());
        auto expanded=FpgaPipelineConfig::fromScene(scene,&error); QVERIFY2(expanded.isValid(),qPrintable(error));
        QCOMPARE(expanded.stages.size(),4); QCOMPARE(expanded.parameterCount(),6); QCOMPARE(expanded.stages.last().ramId,1);
        for(const auto &entry:QList<QPair<QString,int>>{{"rectangle_a",3},{"dashline",4},{"aviahorizont",5},{"RibonScale",6}}) {
            scene.objects={rectangle}; scene.objects[0].type=entry.first;
            if (entry.second==6) {
                QVERIFY(!FpgaPipelineConfig::fromScene(scene,&error).isValid());
                FpgaPipelineConfig legacy; legacy.stages.append({6,1,0}); QVERIFY(legacy.isValid());
                scene.objects[0].iparams=FpgaScalePlaceholder::parameters(true);
            }
            QCOMPARE(FpgaPipelineConfig::fromScene(scene,&error).stages.first().type,entry.second);
        }
        scene.objects={};
        const int limit=ApplicationSettings::fpgaParameterArraySize();
        for(int i=0;i<limit;++i) { auto r=rectangle; r.startParamIndex=i; scene.objects.append(r); }
        const auto fullConfig=FpgaPipelineConfig::fromScene(scene,&error); QVERIFY2(fullConfig.isValid(),qPrintable(error));
        QCOMPARE(fullConfig.stages.size(),limit); QCOMPARE(fullConfig.parameterCount(),limit);
        const auto fullBundle=FpgaPacketCompiler().compile(scene,&error); QVERIFY2(fullBundle.document.isValid(),qPrintable(error));
        QCOMPARE(fullBundle.packets.size(),limit); QCOMPARE(fullBundle.packets.last().objId,limit-1);
        auto extra=rectangle; extra.startParamIndex=limit; scene.objects.append(extra);
        QVERIFY(!FpgaPipelineConfig::fromScene(scene,&error).isValid()); QVERIFY(error.contains(QString::number(limit)));
        scene.objects={rotation}; scene.objects[0].startParamIndex=0; scene.objects[0].memId=-1;
        QVERIFY(!FpgaPipelineConfig::fromScene(scene,&error).isValid());
        scene.objects={rectangle}; scene.objects[0].type="unsupported";
        QVERIFY(!FpgaPipelineConfig::fromScene(scene,&error).isValid());
        scene.objects={rectangle}; scene.objects[0].startParamIndex=1;
        QVERIFY(!FpgaPipelineConfig::fromScene(scene,&error).isValid());
        scene.objects={view}; QVERIFY(!FpgaPipelineConfig::fromScene(scene,&error).isValid());
    }
    void configurablePipelineParameterLimit() {
        QTemporaryDir temp;
        const auto oldPath=qgetenv("AVIONIX_SETTINGS_FILE");
        auto restore=qScopeGuard([&]{qputenv("AVIONIX_SETTINGS_FILE",oldPath);});
        qputenv("AVIONIX_SETTINGS_FILE",temp.filePath("pipeline.ini").toUtf8());
        QCOMPARE(ApplicationSettings::fpgaParameterArraySize(),200);
        auto *p=ProjectManager::instance(); QString error;
        p->createNewProject("Parameter limit",320,160,Qt::black); p->addObject("rectangle");
        const auto bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
        const auto original=FpgaPipelineConfig::fromScene(bundle.document,&error); QVERIFY2(original.isValid(),qPrintable(error));
        QCOMPARE(original.parameterArraySize,200);
        SettingsWindow cancelled; cancelled.show(); QTest::qWait(5);
        auto *field=cancelled.findChild<QSpinBox *>("FpgaParameterArraySizeSpin"); QVERIFY(field);
        QCOMPARE(field->value(),200); QCOMPARE(field->minimum(),1); QCOMPARE(field->maximum(),65536);
        QVERIFY(cancelled.grab().save(QCoreApplication::applicationDirPath()+"/settings-pipeline-limit.png"));
        field->setValue(1000); cancelled.close();
        QCOMPARE(ApplicationSettings::fpgaParameterArraySize(),200);
        SettingsWindow window;
        window.findChild<QSpinBox *>("FpgaParameterArraySizeSpin")->setValue(1000);
        const auto revision=p->sceneRevision();
        QVERIFY(QMetaObject::invokeMethod(&window,"saveSettings",Qt::DirectConnection));
        QCOMPARE(ApplicationSettings::create().value("fpga/parameterArraySize").toInt(),1000);
        QVERIFY(p->sceneRevision()>revision);
        SettingsWindow reopened;
        QCOMPARE(reopened.findChild<QSpinBox *>("FpgaParameterArraySizeSpin")->value(),1000);
        const auto expanded=FpgaPipelineConfig::fromScene(bundle.document,&error); QVERIFY2(expanded.isValid(),qPrintable(error));
        QVERIFY(expanded!=original); QCOMPARE(expanded.parameterArraySize,1000);
        auto expected=original.systemVerilog(); expected.replace("PARAM_ARRAY_SIZE = 200;","PARAM_ARRAY_SIZE = 1000;");
        QCOMPARE(expanded.systemVerilog(),expected);
        FpgaHardwareScene many=bundle.document; many.objects.clear();
        for (int i=0;i<1000;++i) {
            auto object=bundle.document.objects.first(); object.startParamIndex=i; many.objects.append(object);
        }
        const auto full=FpgaPipelineConfig::fromScene(many,&error); QVERIFY2(full.isValid(),qPrintable(error));
        QCOMPARE(full.parameterCount(),1000);
        auto extra=many.objects.last(); extra.startParamIndex=1000; many.objects.append(extra);
        QVERIFY(!FpgaPipelineConfig::fromScene(many,&error).isValid()); QVERIFY(error.contains("1000"));
        const auto textSource=FpgaCompiledDocument::fromDomDocument(textFixture(QString(201,'A')),&error);
        QVERIFY2(FpgaSceneCompiler().compile(textSource,&error).isValid(),qPrintable(error));
        TextObject text;
        QVERIFY(text.setObjectProperty("Позиции ПЛИС (0 — авто)","1000"));
        QVERIFY(!text.setObjectProperty("Позиции ПЛИС (0 — авто)","1001"));
        const auto sv=temp.filePath("tube_config_pkg.sv"), project=temp.filePath("project.xml");
        QVERIFY2(p->exportFpgaConfiguration(sv,bundle.document,&error),qPrintable(error));
        QVERIFY2(p->saveToFile(project),qPrintable(p->lastErrorMessage()));
        QDomDocument saved; QVERIFY(ProjectXmlFile::read(project,&saved,&error));
        QCOMPARE(saved.documentElement().firstChildElement("editor").firstChildElement("fpga-configuration").attribute("parameter-array-size"),QString("1000"));
        // ProjectXmlFile::write сам добавляет декларацию кодировки перед DOM.
        if (saved.firstChild().isProcessingInstruction()) saved.removeChild(saved.firstChild());
        QVERIFY(QMetaObject::invokeMethod(&reopened,"resetAllSettings",Qt::DirectConnection));
        QCOMPARE(ApplicationSettings::fpgaParameterArraySize(),200);
        QCOMPARE(reopened.findChild<QSpinBox *>("FpgaParameterArraySizeSpin")->value(),200);
        QVERIFY(!FpgaSceneCompiler().compile(textSource,&error).isValid()); QVERIFY(error.contains("200"));
        // Проверка доступности поля повторно устанавливает текущее значение.
        QVERIFY(text.setObjectProperty("Позиции ПЛИС (0 — авто)","1000"));
        QVERIFY(!text.setObjectProperty("Позиции ПЛИС (0 — авто)","201"));
        QVERIFY(text.setObjectProperty("Позиции ПЛИС (0 — авто)","200"));
        many.objects.removeLast();
        QVERIFY(!FpgaPipelineConfig::fromScene(many,&error).isValid()); QVERIFY(error.contains("200"));
        // Сохранённый экспорт помнит свой лимит; открытие проекта не меняет глобальные настройки.
        QVERIFY2(p->loadFromFile(project),qPrintable(p->lastErrorMessage()));
        QCOMPARE(ApplicationSettings::fpgaParameterArraySize(),200); QCOMPARE(p->fpgaConfiguration(),expanded);
        QCOMPARE(p->fpgaConfiguration().systemVerilog(),expected);
        QVERIFY(FpgaPipelineConfig::fromScene(bundle.document,&error)!=p->fpgaConfiguration());
        const auto invalid=temp.filePath("invalid.xml");
        for (const auto &value : {QString("0"),QString("65537"),QString("invalid")}) {
            auto doc=saved.cloneNode(true).toDocument();
            doc.documentElement().firstChildElement("editor").firstChildElement("fpga-configuration").setAttribute("parameter-array-size",value);
            QVERIFY(ProjectXmlFile::write(invalid,doc,&error)); QVERIFY(!p->loadFromFile(invalid));
            QVERIFY(p->lastErrorMessage().contains("конфигурац") || p->lastErrorMessage().contains("parameter-array-size"));
            QCOMPARE(p->fpgaConfiguration(),expanded);
        }
        // Старый профиль с обычным лимитом 200 остаётся совместимым.
        auto legacy=saved.cloneNode(true).toDocument();
        auto configuration=legacy.documentElement().firstChildElement("editor").firstChildElement("fpga-configuration");
        configuration.removeAttribute("parameter-array-size");
        QVERIFY(ProjectXmlFile::write(invalid,legacy,&error)); QVERIFY2(p->loadFromFile(invalid),qPrintable(p->lastErrorMessage()));
        QCOMPARE(p->fpgaConfiguration(),original);
        // У старого большого профиля лимит неизвестен: сцена открывается для нового экспорта.
        const auto stage=configuration.firstChildElement("stage");
        for (int i=1;i<1000;++i) configuration.appendChild(stage.cloneNode(true));
        QVERIFY(ProjectXmlFile::write(invalid,legacy,&error)); QVERIFY2(p->loadFromFile(invalid),qPrintable(p->lastErrorMessage()));
        QVERIFY(!p->fpgaConfiguration().isValid());
        auto settings=ApplicationSettings::create();
        settings.setValue("fpga/parameterArraySize",0); settings.sync(); QCOMPARE(ApplicationSettings::fpgaParameterArraySize(),1);
        settings.setValue("fpga/parameterArraySize",70000); settings.sync(); QCOMPARE(ApplicationSettings::fpgaParameterArraySize(),65536);
    }
    void pipelineConfigPersistence() {
        auto *p=ProjectManager::instance(); QTemporaryDir temp; QString error;
        p->createNewProject("config",320,160,Qt::black); p->addObject("rectangle"); p->addObject("text");
        auto bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
        const auto hardware=p->buildCompiledFpgaXml().toByteArray(); const auto revision=p->sceneRevision();
        const auto path=temp.filePath("tube_config_pkg.sv");
        QVERIFY2(p->exportFpgaConfiguration(path,bundle.document,&error),qPrintable(error));
        const auto saved=p->fpgaConfiguration(); QVERIFY(saved.isValid()); QCOMPARE(p->sceneRevision(),revision);
        QCOMPARE(p->buildCompiledFpgaXml().toByteArray(),hardware);
        QFile sv(path); QVERIFY(sv.open(QIODevice::ReadOnly)); const auto original=sv.readAll(); sv.close();
        QCOMPARE(original,saved.systemVerilog());
        QVERIFY(!p->exportFpgaConfiguration(temp.filePath("missing/file.sv"),bundle.document,&error)); QCOMPARE(p->fpgaConfiguration(),saved);
        auto invalid=bundle.document; invalid.objects.clear();
        QVERIFY(!p->exportFpgaConfiguration(path,invalid,&error));
        QVERIFY(sv.open(QIODevice::ReadOnly)); QCOMPARE(sv.readAll(),original); sv.close();
        const auto project=temp.filePath("project.xml"); QVERIFY(p->saveToFile(project));
        p->createNewProject("reset",320,160,Qt::black); QVERIFY(!p->fpgaConfiguration().isValid());
        QVERIFY2(p->loadFromFile(project),qPrintable(p->lastErrorMessage())); QCOMPARE(p->fpgaConfiguration(),saved);
        for(const auto &object:p->getObjects()) if(auto *r=dynamic_cast<RectangleObject *>(object.data())) QVERIFY(p->setObjectProperty(r,"X","25"));
        p->addEditorLayer(); QVERIFY(p->groupObjects({0,1})>=0);
        bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error); QCOMPARE(FpgaPipelineConfig::fromScene(bundle.document,&error),saved);
        p->addObject("dashline"); bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY(FpgaPipelineConfig::fromScene(bundle.document,&error)!=saved); QVERIFY(p->undo());
        QFile xml(project); QVERIFY(xml.open(QIODevice::ReadOnly)); QDomDocument doc; QVERIFY(doc.setContent(xml.readAll())); xml.close();
        auto stage=doc.documentElement().firstChildElement("editor").firstChildElement("fpga-configuration").firstChildElement("stage");
        QVERIFY(!stage.isNull()); stage.setAttribute("type",99);
        QVERIFY(xml.open(QIODevice::WriteOnly)); auto text=doc.toString(); text.replace("windows-1251","UTF-8"); xml.write(text.toUtf8()); xml.close();
        const auto objects=p->getObjects(); QVERIFY(!p->loadFromFile(project)); QCOMPARE(p->getObjects(),objects); QCOMPARE(p->fpgaConfiguration(),saved);
    }
    void pipelineConfigInterface() {
        auto *p=ProjectManager::instance(); QTemporaryDir temp;
        p->createNewProject("config UI",320,160,Qt::black); p->addObject("rectangle");
        FpgaStreamingPanel panel; panel.resize(420,130); panel.show();
        QTest::qWait(5);
        auto *button=panel.findChild<QToolButton *>("ExportFpgaConfigurationButton"); QVERIFY(button); QVERIFY(!button->icon().isNull());
        auto *scroll=panel.findChild<QScrollArea *>(); QVERIFY(scroll);
        auto *flow=dynamic_cast<FlowLayout *>(scroll->widget()->layout()); QVERIFY(flow);
        QCOMPARE(flow->count(),6); QCOMPARE(flow->itemAt(3)->widget(),button);
        auto *uart=qobject_cast<QToolButton *>(flow->itemAt(2)->widget()); QVERIFY(uart);
        QVERIFY(uart->toolTip().startsWith("UART"));
        QCOMPARE(button->size(),uart->size()); QCOMPARE(button->iconSize(),uart->iconSize());
        QCOMPARE(button->geometry().left(),uart->geometry().right()+1+flow->spacing());
        QCOMPARE(button->geometry().top(),uart->geometry().top());
        QVERIFY(panel.findChildren<QLabel *>().isEmpty());
        panel.grab().save(QCoreApplication::applicationDirPath()+"/fpga-controls.png");
        const auto path=temp.filePath("tube_config_pkg.sv"); bool inspected=false;
        QTimer::singleShot(0,&panel,[&] {
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget()); if(!dialog) return;
            inspected=dialog->objectName()=="FpgaConfigurationDialog";
            auto *field=dialog->findChild<QLineEdit *>("FpgaConfigurationPathEdit"); if(!field) { dialog->reject(); return; }
            field->setText(path);
            dialog->grab().save(QCoreApplication::applicationDirPath()+"/fpga-configuration-export.png"); dialog->accept();
        });
        panel.exportConfiguration(); QVERIFY(inspected); QVERIFY(QFileInfo::exists(path));
        p->addObject("dashline");
        const auto previous=p->fpgaConfiguration();
        bool warned=false,cancelled=false; QTimer respond;
        connect(&respond,&QTimer::timeout,&panel,[&] {
            if(auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                if(auto *box=qobject_cast<QMessageBox *>(d)) {
                    warned=box->text().contains("tube_config_pkg.sv"); box->accept();
                } else if(d->objectName()=="FpgaConfigurationDialog") {
                    cancelled=true; d->reject();
                }
            }
        });
        respond.start(5); panel.exportConfiguration(); respond.stop(); QCOMPARE(p->fpgaConfiguration(),previous);
        QVERIFY(warned && cancelled); QVERIFY(p->undo());
        MainWindow window; QVERIFY(window.findChild<QAction *>("ExportFpgaConfigurationAction"));
    }
    void uartAutomaticallyExportsConfig() {
#ifndef Q_OS_UNIX
        QSKIP("UART UI integration uses a Unix pseudo-terminal.");
#else
        auto *p=ProjectManager::instance(); QTemporaryDir temp; QString error;
        p->createNewProject("UART config",320,160,Qt::black); p->addObject("rectangle");
        PtyCapture capture; QVERIFY(capture.master>=0);
        const auto bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(bundle.document.isValid(),qPrintable(error));
        const auto path=temp.filePath("tube_config_pkg.sv");
        FpgaStreamingPanel panel; panel.resize(480,130); panel.show(); panel.toggleUartMode();
        bool inspected=false;
        QTimer::singleShot(0,&panel,[&] {
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget()); if(!dialog) return;
            inspected=dialog->objectName()=="UartStreamingDialog" && !QFileInfo::exists(path);
            dialog->findChild<QComboBox *>("UartPortCombo")->setCurrentText(QString::fromLocal8Bit(capture.name));
            dialog->findChild<QSpinBox *>("UartLoadBaudRateSpin")->setValue(57600);
            dialog->findChild<QSpinBox *>("UartBaudRateSpin")->setValue(115200);
            dialog->findChild<QLineEdit *>("FpgaConfigurationPathEdit")->setText(path);
            dialog->grab().save(QCoreApplication::applicationDirPath()+"/uart-configuration.png"); dialog->accept();
        });
        panel.startStreaming(); QVERIFY(inspected); QVERIFY(QFileInfo::exists(path)); QVERIFY(p->fpgaConfiguration().isValid());
        const auto expected=QByteArray(1,char(0))+FpgaUartTransport::sceneBytes(bundle);
        QTRY_VERIFY_WITH_TIMEOUT(capture.data().size()>=expected.size(),3000); QCOMPARE(capture.data(),expected);
        auto *transport=panel.findChild<FpgaUartTransport *>(); QVERIFY(transport && transport->isRunning());
        bool warned=false; QTimer closeWarning;
        connect(&closeWarning,&QTimer::timeout,&panel,[&] { if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) { warned=true; box->accept(); } });
        closeWarning.start(5);
        const auto rectangle=p->getObjectAt(0); QVERIFY(p->setObjectProperty(rectangle.data(),"X","20"));
        QTRY_VERIFY_WITH_TIMEOUT(capture.data().size()>expected.size(),1500); QVERIFY(transport->isRunning()); QVERIFY(!warned);
        p->addObject("dashline"); QTRY_VERIFY_WITH_TIMEOUT(warned,1500); QVERIFY(!transport->isRunning());
        closeWarning.stop(); panel.stopStreaming();
#endif
    }
    void uartConfigFailureAndCancel() {
        auto *p=ProjectManager::instance(); QTemporaryDir temp;
        p->createNewProject("UART file error",320,160,Qt::black); p->addObject("rectangle");
        FpgaStreamingPanel panel; panel.toggleUartMode();
        auto *transport=panel.findChild<FpgaUartTransport *>(); QVERIFY(transport);
        QSignalSpy failed(transport,&FpgaUartTransport::failed),launch(&panel,&FpgaStreamingPanel::simulatorLaunchRequested);
        bool configured=false,warning=false,refreshed=false; QTimer respond;
        connect(&respond,&QTimer::timeout,&panel,[&] {
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget()); if(!dialog) return;
            if(dialog->objectName()=="UartStreamingDialog") {
                configured=true;
                auto *refresh=dialog->findChild<QPushButton *>("SecondaryButton");
                // Shortcut delivery requires the offscreen window to finish activation.
                dialog->activateWindow(); QTest::qWait(5);
                QSignalSpy clicked(refresh,&QPushButton::clicked);
                QTest::keySequence(dialog,QKeySequence("Alt+R"));
                QTest::qWait(150);
                refreshed=clicked.size()==1;
                dialog->findChild<QComboBox *>("UartPortCombo")->setCurrentText("not-a-real-port");
                dialog->findChild<QLineEdit *>("FpgaConfigurationPathEdit")->setText(temp.filePath("missing/tube_config_pkg.sv"));
                dialog->accept();
            } else if(auto *box=qobject_cast<QMessageBox *>(dialog)) { warning=true; box->accept(); }
        });
        respond.start(5); panel.startStreaming(); respond.stop();
        QVERIFY2(configured && warning && refreshed, qPrintable(QString("configured=%1 warning=%2 refreshed=%3").arg(configured).arg(warning).arg(refreshed))); QVERIFY(!p->fpgaConfiguration().isValid());
        QVERIFY(!transport->isRunning()); QVERIFY(failed.isEmpty()); QVERIFY(launch.isEmpty());
        const auto cancelled=temp.filePath("cancelled.sv");
        QTimer::singleShot(0,&panel,[&] {
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget()); if(!dialog) return;
            dialog->findChild<QLineEdit *>("FpgaConfigurationPathEdit")->setText(cancelled); dialog->reject();
        });
        panel.startStreaming(); QVERIFY(!QFileInfo::exists(cancelled)); QVERIFY(!p->fpgaConfiguration().isValid());
        QVERIFY(!transport->isRunning()); QVERIFY(launch.isEmpty());
    }
    void uartDialogLayout() {
        auto *p=ProjectManager::instance();
        p->createNewProject("uart dialog",1024,768,Qt::black);p->addObject("layer3d");p->addObject("rectangle");
        FpgaStreamingPanel panel;
        bool inspected=false;QString issue;
        bool mismatch=false,warned=false;
        auto inspectDialog=[&](){
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if(!dialog) return;
            if(auto *box=qobject_cast<QMessageBox *>(dialog)) {
                warned=box->text().contains("tube_config_pkg.sv");
                if(!mismatch) issue="Unexpected UART configuration warning.";
                box->grab().save(QCoreApplication::applicationDirPath()+"/fpga-configuration-mismatch.png");
                box->accept(); return;
            }
            inspected=dialog->objectName()=="UartStreamingDialog";
            QList<QPair<QString,QRect>> rectangles;
            for(auto *widget:dialog->findChildren<QWidget *>()) {
                if(!qobject_cast<QAbstractSpinBox *>(widget) && !qobject_cast<QComboBox *>(widget)
                    && !qobject_cast<QPushButton *>(widget) && widget->objectName()!="FpgaConfigurationPathEdit") continue;
                QRect rect(widget->mapTo(dialog,QPoint()),widget->size());
                if(!dialog->rect().contains(rect)) issue="Control lies outside UART dialog.";
                for(const auto &other:rectangles) if(other.second.intersects(rect)) issue=QString("UART controls overlap: %1 and %2").arg(other.first,widget->objectName());
                rectangles.append({widget->objectName(),rect});
            }
            if(!dialog->findChild<QLabel *>("ConfigurationAutoSaveNotice")) issue="UART automatic save notice is missing.";
            if(dialog->findChild<QLabel *>("ConfigurationSummary") || dialog->findChild<QLabel *>("ConfigurationNotice")
                || dialog->findChild<QLabel *>("ConfigurationMismatchWarning")) issue="UART contains redundant configuration details.";
            for(auto *label:dialog->findChildren<QLabel *>()) {
                const QRect rect(label->mapTo(dialog,QPoint()),label->size());
                for(const auto &other:rectangles) if(other.second.intersects(rect)) issue=QString("UART labels overlap: %1 and %2").arg(other.first,label->objectName());
                rectangles.append({label->objectName(),rect});
                if(label->wordWrap()) {
                    if(label->height()<label->heightForWidth(label->width())) issue="UART configuration text is clipped.";
                    const auto textBounds=label->fontMetrics().boundingRect(QRect(0,0,label->contentsRect().width(),10000),Qt::TextWordWrap,label->text());
                    if(textBounds.height()>label->contentsRect().height()) issue="UART configuration text exceeds its contents rectangle.";
                }
            }
            dialog->grab().save(QCoreApplication::applicationDirPath()+"/uart-dialog.png");
            dialog->reject();
        };
        QTimer inspect; connect(&inspect,&QTimer::timeout,&panel,inspectDialog); inspect.start(5);
        panel.toggleUartMode();panel.startStreaming();
        QVERIFY(inspected);QVERIFY2(issue.isEmpty(),qPrintable(issue));
        QVERIFY(!p->fpgaConfiguration().isValid());
        QVERIFY(!panel.findChild<FpgaUartTransport *>()->isRunning());
        QTemporaryDir temp; QString error;
        const auto bundle=FpgaProjectPacketBuilder::buildCurrentProject(&error);
        QVERIFY2(p->exportFpgaConfiguration(temp.filePath("tube_config_pkg.sv"),bundle.document,&error),qPrintable(error));
        p->addObject("dashline"); mismatch=true; inspected=false;
        panel.startStreaming();
        inspect.stop(); QVERIFY(inspected && warned);QVERIFY2(issue.isEmpty(),qPrintable(issue));
        QVERIFY(!panel.findChild<FpgaUartTransport *>()->isRunning());
    }
    void longLabelsAndWarnings() {
        auto *p=ProjectManager::instance();
        p->createNewProject("labels",1024,768,Qt::black);
        const int index=p->addObject("rectangle");QVERIFY(index>=0);
        p->getObjectAt(index)->setCustomName(QString(200,QLatin1Char('W')));
        ObjectListPanel list;list.refreshList();list.resize(220,220);list.show();QTest::qWait(5);
        for(auto *box:list.findChildren<QCheckBox *>())
            QVERIFY(list.rect().contains(QRect(box->mapTo(&list,QPoint()),box->size())));
        ObjectPropertiesPanel properties;properties.showObjectProperties(index);
        properties.resize(260,220);properties.show();QTest::qWait(5);
        FpgaSimulatorPanel simulator;
        FpgaPacketBundle bundle;bundle.document.width=320;bundle.document.height=240;
        for(int i=0;i<40;++i) bundle.warnings.append(QStringLiteral("Длинное сообщение симулятора %1").arg(i));
        simulator.loadBundle(bundle);simulator.resize(320,320);simulator.show();QTest::qWait(5);
        QVERIFY(simulator.minimumSizeHint().height()<=320);
        auto *warnings=simulator.findChild<QScrollArea *>();QVERIFY(warnings);
        QVERIFY(warnings->verticalScrollBar()->maximum()>0);
    }
    void uartDebugObjectsAndCancellation() {
#ifndef Q_OS_UNIX
        QSKIP("UART byte capture uses a Unix pseudo-terminal.");
#else
        FpgaHardwareScene scene; scene.width = 640; scene.height = 480;
        const QString word(38, '0');
        scene.memories = {{FpgaMemoryKind::StaticMask, QString(8192, '7')}, {FpgaMemoryKind::FontAtlas, QString(32, '7')}};
        scene.objects = {{"staticgroup", {word, word}, 0, 0}, {"symbols", {word}, 2, 1},
                         {"rectangle", {word}, 3, -1}, {"symbols", {word}, 4, 1},
                         {"layer3d", {word}, 5, -1}};
        QString error; const auto bundle = FpgaPacketCompiler().compile(scene, &error); QVERIFY2(error.isEmpty(), qPrintable(error));
        QList<QByteArray> steps(5);
        for (const auto &packet : bundle.packets) steps[packet.objectIndex].append(packet.bytes);
        QVERIFY(steps[0].size() > 1024); // Несколько init и блоков маски должны уйти одним шагом.
        QCOMPARE(steps[3].size(), 34); // Общий шрифт повторно не загружается.
        QCOMPARE(steps[4].size(), 30); // Один кадр 0x06 с 19 байтами параметров.
        PtyCapture capture; QVERIFY(capture.master >= 0);
        FpgaUartTransport sender;
        QSignalSpy sent(&sender, &FpgaUartTransport::debugObjectSent), failed(&sender, &FpgaUartTransport::failed);
        QSignalSpy requested(&sender, &FpgaUartTransport::positionRequested), setup(&sender, &FpgaUartTransport::setupComplete);
        FpgaUartConfig config; config.portName = QString::fromLocal8Bit(capture.name); config.loadBaudRate = 57600; config.debugMode = true;
        QVERIFY(sender.startStreaming(bundle, config, &error));
        QTRY_VERIFY_WITH_TIMEOUT(sent.count() == 1 || !failed.isEmpty(), 3000); QVERIFY(failed.isEmpty());
        QByteArray expected = QByteArray(1, char(0)) + steps[0];
        QTRY_COMPARE_WITH_TIMEOUT(capture.data(), expected, 1000);
        auto changed = bundle; changed.packets.last().bytes = "must not be sent";
        sender.updateScene(changed); sender.updatePosition("must not be sent");
        QTest::qWait(60); QCOMPARE(capture.data(), expected); QCOMPARE(sent.count(), 1);
        for (int i = 1; i < steps.size(); ++i) {
            QVERIFY(sender.advanceDebugObject());
            QTRY_COMPARE_WITH_TIMEOUT(sent.count(), i + 1, 1500);
            expected += steps[i]; QTRY_COMPARE_WITH_TIMEOUT(capture.data(), expected, 1000);
            if (i < steps.size() - 1) { QTest::qWait(30); QCOMPARE(capture.data(), expected); }
        }
        QTRY_VERIFY_WITH_TIMEOUT(!sender.isRunning(), 1000);
        QByteArray fullScene(1, char(0)); for (const auto &packet : bundle.packets) fullScene += packet.bytes;
        QCOMPARE(expected, fullScene); // Включая одно начальное положение 3D, без дальнейшей трансляции.
        QVERIFY(requested.isEmpty()); QVERIFY(setup.isEmpty()); QVERIFY(!sender.advanceDebugObject());
        sent.clear(); QVERIFY(sender.startStreaming(bundle, config, &error));
        QTRY_COMPARE_WITH_TIMEOUT(sent.count(), 1, 1500);
        QElapsedTimer timer; timer.start(); sender.stopStreaming(); QVERIFY(timer.elapsed() < 500);
        expected += QByteArray(1, char(0)) + steps[0]; QTRY_COMPARE_WITH_TIMEOUT(capture.data(), expected, 1000);
        QVERIFY(failed.isEmpty());
#endif
    }
    void uartDebugInterface() {
#ifndef Q_OS_UNIX
        QSKIP("UART UI check uses a Unix pseudo-terminal.");
#else
        auto *p = ProjectManager::instance(); QTemporaryDir temp; QString error;
        p->createNewProject("UART debug", 640, 480, Qt::black); p->addObject("rectangle"); p->addObject("rectangle");
        const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error); QVERIFY2(error.isEmpty(), qPrintable(error));
        PtyCapture capture; QVERIFY(capture.master >= 0);
        FpgaStreamingPanel panel; panel.resize(480, 130); panel.show(); panel.toggleSimulatorMode(); panel.toggleUartMode();
        const int panelLayoutItems = panel.layout()->count();
        auto *transport = panel.findChild<FpgaUartTransport *>(); QVERIFY(transport);
        QSignalSpy sent(transport, &FpgaUartTransport::debugObjectSent);
        bool configured = false;
        const auto configure = [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()); if (!dialog) return;
            auto *mode = dialog->findChild<QComboBox *>("UartUploadModeCombo"); if (!mode) { dialog->reject(); return; }
            mode->setCurrentIndex(1); configured = true;
            dialog->findChild<QComboBox *>("UartPortCombo")->setCurrentText(QString::fromLocal8Bit(capture.name));
            dialog->findChild<QSpinBox *>("UartLoadBaudRateSpin")->setValue(57600);
            dialog->findChild<QLineEdit *>("FpgaConfigurationPathEdit")->setText(temp.filePath("tube_config_pkg.sv"));
            configured = configured && !dialog->findChild<QSpinBox *>("UartIntervalSpin")->isEnabled();
            dialog->grab().save(QCoreApplication::applicationDirPath() + "/uart-debug-dialog.png"); dialog->accept();
        };
        QTimer::singleShot(0, &panel, configure);
        panel.startStreaming(); QVERIFY(configured);
        QTRY_COMPARE_WITH_TIMEOUT(sent.count(), 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(capture.data(), QByteArray(1, char(0)) + bundle.packets.first().bytes, 1000);
        auto *progress = panel.findChild<QDialog *>("UartDebugDialog");
        QVERIFY(progress && progress->isWindow() && progress->isVisible() && !progress->isModal());
        QCOMPARE(panel.layout()->count(), panelLayoutItems); QVERIFY(!panel.findChild<QWidget *>("UartDebugControls"));
        auto *next = progress->findChild<QPushButton *>("UartDebugNextButton"); QVERIFY(next && next->isEnabled() && next->isVisible());
        auto *stop = progress->findChild<QPushButton *>("UartDebugStopButton"); QVERIFY(stop && stop->isEnabled());
        auto *status = progress->findChild<QLabel *>("UartDebugStatus"); QVERIFY(status && status->text().contains("1 из 2"));
        QVERIFY(progress->findChild<QLabel *>("UartDebugDetails")->text().contains("Параметры 0–0"));
        QList<QRect> occupied;
        for (auto *widget : progress->findChildren<QWidget *>()) {
            if (!qobject_cast<QLabel *>(widget) && !qobject_cast<QPushButton *>(widget)) continue;
            const QRect rect(widget->mapTo(progress, QPoint()), widget->size());
            QVERIFY(progress->rect().contains(rect));
            for (const auto &other : occupied) QVERIFY(!other.intersects(rect));
            occupied.append(rect);
        }
        progress->grab().save(QCoreApplication::applicationDirPath() + "/uart-debug-progress.png");
        panel.grab().save(QCoreApplication::applicationDirPath() + "/fpga-controls-during-debug.png");
        // Редактирование проекта во время паузы не меняет снимок отправляемой сцены.
        const auto paused = capture.data(); QVERIFY(p->setObjectProperty(p->getObjectAt(0).data(), "X", "100"));
        QTest::qWait(40); QCOMPARE(capture.data(), paused);
        next->click(); QTRY_COMPARE_WITH_TIMEOUT(sent.count(), 2, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(!transport->isRunning(), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("завершена"), 1000); QVERIFY(!next->isEnabled());
        QTRY_COMPARE_WITH_TIMEOUT(capture.data(), QByteArray(1, char(0)) + FpgaUartTransport::sceneBytes(bundle), 1000);
        QTRY_COMPARE_WITH_TIMEOUT(stop->text(), QString("Закрыть"), 1000);
        stop->click(); QVERIFY(!progress->isVisible());
        for (int action = 0; action < 3; ++action) {
            sent.clear(); QTimer::singleShot(0, &panel, configure); panel.startStreaming();
            QTRY_COMPARE_WITH_TIMEOUT(sent.count(), 1, 1500);
            QVERIFY(progress->isVisible()); QCOMPARE(stop->text(), QString("Остановить"));
            QTest::qWait(20); const auto pausedBytes = capture.data();
            if (action == 0) {
                stop->click(); QVERIFY(progress->isVisible()); QCOMPARE(stop->text(), QString("Закрыть"));
                QVERIFY(status->text().contains("остановлена")); stop->click();
            } else if (action == 1) progress->close();
            else QTest::keyClick(progress, Qt::Key_Escape);
            QTRY_VERIFY_WITH_TIMEOUT(!transport->isRunning(), 1000);
            QVERIFY(!progress->isVisible()); QTest::qWait(30); QCOMPARE(capture.data(), pausedBytes);
            QCOMPARE(panel.layout()->count(), panelLayoutItems);
        }
        panel.stopStreaming();
#endif
    }
    void layer3dUartLifecycle() {
#ifndef Q_OS_UNIX
        QSKIP("UART byte capture uses a Unix pseudo-terminal.");
#else
        auto *p = ProjectManager::instance(); QTemporaryDir temp;
        const auto configPath = temp.filePath("tube_config_pkg.sv");
        for (const bool mixed : {false, true}) {
            PtyCapture capture; QVERIFY(capture.master >= 0);
            QVERIFY(p->createNewProject("3D UART", 640, 480, Qt::black));
            if (mixed) QCOMPARE(p->addObject("rectangle"), 0);
            QCOMPARE(p->addObject("layer3d"), 0);
            auto *view = p->threeDViewObject();
            FpgaStreamingPanel panel; panel.toggleUartMode();
            auto *transport = panel.findChild<FpgaUartTransport *>(); QVERIFY(transport);
            QSignalSpy failure(transport, &FpgaUartTransport::failed);
            int interval = 20;
            bool debugMode = false;
            QString warning; QTimer respond;
            connect(&respond, &QTimer::timeout, &panel, [&] {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog) return;
                if (auto *box = qobject_cast<QMessageBox *>(dialog)) {
                    warning = box->text(); box->accept(); return;
                }
                auto *port = dialog->findChild<QComboBox *>("UartPortCombo");
                auto *path = dialog->findChild<QLineEdit *>("FpgaConfigurationPathEdit");
                if (!port || bool(path) != mixed) { dialog->reject(); return; }
                if (path) path->setText(configPath);
                port->setCurrentText(QString::fromLocal8Bit(capture.name));
                dialog->findChild<QSpinBox *>("UartIntervalSpin")->setValue(interval);
                dialog->findChild<QComboBox *>("UartUploadModeCombo")->setCurrentIndex(debugMode ? 1 : 0);
                dialog->findChild<QSpinBox *>("UartLoadBaudRateSpin")->setValue(57600);
                dialog->accept();
            });
            respond.start(5);
            QString error; const auto bundle = FpgaProjectPacketBuilder::buildCurrentProject(&error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            const auto prefix = QByteArray(1, char(0)) + FpgaUartTransport::sceneBytes(bundle);
            const auto initial = bundle.packets.last().bytes;
            panel.startStreaming();
            QVERIFY2(transport->isRunning(), qPrintable(warning));
            QCOMPARE(QFileInfo::exists(configPath), mixed);
            QTRY_VERIFY_WITH_TIMEOUT(capture.data().startsWith(prefix + initial + initial), 2000);
            QVERIFY(p->setObjectProperty(view, "Положение", "Слева"));
            QVERIFY(p->setObjectProperty(view, "Включен", "нет"));
            QVERIFY(p->setAircraftState(1.25, 2.5, -12.75, 135, 23));
            auto disabled = FpgaPacketCompiler::layer3dPacket(view->serializeInit()).bytes;
            QCOMPARE(quint8(disabled[7]) & 3, 0);
            QTRY_VERIFY_WITH_TIMEOUT(capture.data().contains(disabled + disabled), 1500);
            QVERIFY(p->setAircraftState(25, 42, 500, 35, 1023));
            disabled = FpgaPacketCompiler::layer3dPacket(view->serializeInit()).bytes;
            QTRY_VERIFY_WITH_TIMEOUT(capture.data().contains(disabled + disabled), 1500);
            QVERIFY(p->setObjectProperty(view, "Включен", "да"));
            const auto enabled = FpgaPacketCompiler::layer3dPacket(view->serializeInit()).bytes;
            QCOMPARE(quint8(enabled[7]) & 3, 1);
            for (const bool remove : {false, true}) {
                QTRY_VERIFY_WITH_TIMEOUT(capture.data().endsWith(enabled), 1500);
                const auto offset = capture.data().size();
                if (remove) QVERIFY(p->removeObjects({0}));
                else QVERIFY(p->setObjectExportEnabled(0, false));
                QTRY_VERIFY_WITH_TIMEOUT(capture.data().mid(offset).endsWith(disabled), 1500);
                QTest::qWait(80);
                QCOMPARE(capture.data().mid(offset).count(disabled), 1);
                QVERIFY(capture.data().endsWith(disabled));
                QVERIFY2(transport->isRunning(), qPrintable(warning));
                if (!remove) QVERIFY(p->setObjectExportEnabled(0, true));
            }
            QVERIFY(p->undo());
            QTRY_VERIFY_WITH_TIMEOUT(capture.data().endsWith(enabled), 1500);
            panel.stopStreaming();
            QVERIFY2(warning.isEmpty(), qPrintable(warning)); QVERIFY(failure.isEmpty());
            const auto stream = capture.data().mid(prefix.size());
            QCOMPARE(stream.size() % 30, 0);
            for (int i = 0; i < stream.size(); i += 30)
                QCOMPARE(stream.mid(i, 7), QByteArray::fromHex("5341494e001806"));

            if (mixed) continue;
            debugMode = true;
            QSignalSpy sent(transport, &FpgaUartTransport::debugObjectSent);
            auto offset = capture.data().size();
            panel.startStreaming();
            QTRY_VERIFY_WITH_TIMEOUT(sent.count() == 1 && !transport->isRunning(), 2000);
            QTRY_COMPARE_WITH_TIMEOUT(capture.data().mid(offset), prefix + enabled, 1000);
            panel.stopStreaming();

            // Последнее положение должно заменить ожидающее даже при интервале в минуту.
            debugMode = false;
            interval = 60000;
            offset = capture.data().size();
            panel.startStreaming();
            QTRY_COMPARE_WITH_TIMEOUT(capture.data().mid(offset), prefix + enabled, 2000);
            QVERIFY(p->setAircraftState(5, 6, 12, 90, 17));
            QTest::qWait(50);
            auto last = p->threeDViewObject()->serializeInit();
            BitParser::inject(last, 0, 1, 0);
            QVERIFY(p->removeObjects({0}));
            QTRY_COMPARE_WITH_TIMEOUT(capture.data().mid(offset),
                prefix + enabled + FpgaPacketCompiler::layer3dPacket(last).bytes, 1000);
            panel.stopStreaming();
            QVERIFY(!QFileInfo::exists(configPath));
            QVERIFY2(warning.isEmpty(), qPrintable(warning)); QVERIFY(failure.isEmpty());
        }
#endif
    }
    void serialSession() {
#ifndef Q_OS_UNIX
        QSKIP("Pseudo-terminal integration check runs on Unix; byte-level checks also run on Windows.");
#else
        PtyCapture capture;
        QVERIFY(capture.master>=0);
        FpgaPacketBundle bundle;
        FpgaPacket ordinary;ordinary.type=FpgaPacketType::Parameter;ordinary.payloadSize=19;
        ordinary.bytes=FpgaPacketFramer::frame(3,FpgaPacketCompiler::parameterPayload(0,QByteArray(19,'A')));
        bundle.packets={ordinary,FpgaPacketCompiler::layer3dPacket(QString(38,'0'))};
        QCOMPARE(FpgaUartTransport::sceneBytes(bundle), ordinary.bytes);
        FpgaUartTransport sender;
        QSignalSpy failed(&sender,&FpgaUartTransport::failed);
        QSignalSpy setup(&sender,&FpgaUartTransport::setupComplete);
        FpgaUartConfig config;config.portName=QString::fromLocal8Bit(capture.name);config.loadBaudRate=57600;config.intervalMs=20;
        int requested=0;
        auto provider = [&](){
            ++requested;QString hex(38,'0');BitParser::inject(hex,2,19,requested);
            sender.updatePosition(FpgaPacketCompiler::layer3dPacket(hex).bytes);
        };
        auto connection=connect(&sender,&FpgaUartTransport::positionRequested,this,provider);
        QString error;QVERIFY(sender.startStreaming(bundle,config,&error));
        QTRY_VERIFY_WITH_TIMEOUT(setup.count()>0 || failed.count()>0,3000);
        QVERIFY2(failed.isEmpty(),qPrintable(failed.isEmpty()?QString():failed.first().first().toString()));
        QTRY_VERIFY_WITH_TIMEOUT(requested>=6,1500);
        sender.updateScene(bundle); // Неизмененные маски не должны загружаться повторно.
        disconnect(connection);
        QTest::qWait(50);
        for(int i=100;i<=999;++i) {
            QString hex(38,'0');BitParser::inject(hex,2,19,i);
            sender.updatePosition(FpgaPacketCompiler::layer3dPacket(hex).bytes);
        }
        auto lastX=[&](){
            auto data=capture.data();int offset=1,result=-1;
            while(offset+11<=data.size()) {
                int size=6+(quint8(data[offset+4])<<8)+quint8(data[offset+5]);
                if(offset+size>data.size()) break;
                if(size==30 && quint8(data[offset+6])==6) {
                    auto payload=data.mid(offset+7,19);std::reverse(payload.begin(),payload.end());
                    result=BitParser::extract(QString::fromLatin1(payload.toHex()),2,19);
                }
                offset+=size;
            }
            return result;
        };
        QTRY_COMPARE_WITH_TIMEOUT(lastX(),999,1000);
        sender.stopStreaming();
        QTest::qWait(10);
        QByteArray bytes=capture.data();
        const auto prefix=QByteArray(1,char(0))+FpgaUartTransport::sceneBytes(bundle);
        QVERIFY(bytes.startsWith(prefix));bytes.remove(0,prefix.size());
        int poses=0;
        while(!bytes.isEmpty()) {
            QVERIFY(bytes.startsWith("SAIN"));QVERIFY(bytes.size()>=11);
            const int size=6+(quint8(bytes[4])<<8)+quint8(bytes[5]);
            QVERIFY(bytes.size()>=size);QCOMPARE(quint8(bytes[6]),quint8(6));
            const auto packet=bytes.left(size);
            QCOMPARE(packet.right(4).toHex(),QByteArray::number(FpgaPacketFramer::fletcher32(packet.left(size-4)),16).rightJustified(8,'0'));
            QCOMPARE(size,30);++poses;
            bytes.remove(0,size);
        }
        QVERIFY(poses>=5 && poses<20);QVERIFY(failed.isEmpty());
        connection=connect(&sender,&FpgaUartTransport::positionRequested,this,provider);
        requested=0;config.intervalMs=0;
        QVERIFY(sender.startStreaming(bundle,config,&error));
        QTRY_VERIFY_WITH_TIMEOUT(requested>=20,1500);
        sender.stopStreaming();
#endif
    }
};
QTEST_MAIN(ProtocolTests)
#include "ProtocolTests.moc"
