// FpgaSceneCompiler - преобразование XML-модели и текста в аппаратную сцену.

#include "fpga/compiler/FpgaSceneCompiler.h"
#include "fpga/compiler/FpgaResourceLimits.h"
#include "fpga/compiler/FpgaScalePlaceholder.h"
#include "fpga/model/BankScaleFormat.h"
#include "ApplicationSettings.h"

#include "BitParser.h"
#include "FpgaSchemaRegistry.h"
#include "text/TextLayout.h"

#include <QRect>

namespace {
constexpr int memoryBankCount = 256;

int field(const QString &hex, const ParamSchema &schema, const QString &name)
{
    const auto info = schema.value(name);
    return int(BitParser::extract(hex, info.offset, info.size));
}

QString symbolInit(const ParamSchema &schema, quint32 color, const QRect &rect, int address)
{
    QString hex(38, '0');
    const QMap<QString, quint32> values = {
        {"enb", 1u}, {"color", color},
        {"x", quint32(rect.x())}, {"y", quint32(rect.y())},
        {"w", quint32(rect.width())}, {"h", quint32(rect.height())}, {"addr", quint32(address)}
    };
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        const auto info = schema.value(it.key());
        BitParser::inject(hex, info.offset, info.size, it.value());
    }
    return hex;
}
}

FpgaHardwareScene FpgaSceneCompiler::compile(const FpgaCompiledDocument &document, QString *errorMessage,
                                             const FpgaHardwareScene *loaded) const
{
    if (errorMessage)
        errorMessage->clear();
    auto fail = [errorMessage](const QString &message) {
        if (errorMessage)
            *errorMessage = message;
        return FpgaHardwareScene{};
    };
    if (!document.isValid())
        return fail(QStringLiteral("Нельзя подготовить аппаратную сцену: неверные размеры проекта."));

    FpgaHardwareScene scene;
    scene.projectName = document.projectName;
    scene.width = document.width;
    scene.height = document.height;
    scene.backgroundColor = document.backgroundColor;
    scene.schemas = document.schemas;
    scene.schemas.remove("font");
    scene.schemas.remove("text");
    const auto staticSchema = FpgaSchemaRegistry::instance()->buildSchema("staticgroup");
    scene.warnings = document.warnings;

    const int memoryCapacity = FpgaResourceLimits::staticPixels();
    const int parameterLimit = ApplicationSettings::fpgaParameterArraySize();
    const QString disabled(38, '0');
    const QRect screen(0, 0, scene.width, scene.height);
    QMap<int, int> fontBanks;
    QMap<int, QMap<QPair<QChar, int>, int>> clippedGlyphs;
    QList<QRect> stageGlyphs;
    bool overlappingGlyphs = false;
    bool firstScale = true;
    bool pitchScaleWarning = false;
    bool bankScaleWarning = false;
    bool compassScaleWarning = false;
    int nextParameter = 0;
    const auto textSchema = document.schemas.value("text");
    for (const auto &source : document.objects) {
        if (source.type == QStringLiteral("text")) {
            QString characters;
            for (const auto &code : source.data.split(',', Qt::SkipEmptyParts))
                characters.append(QChar(static_cast<ushort>(code.toUInt())));

            for (const auto &hex : source.iparams) {
                const int count = field(hex, textSchema, "char_count");
                const int fontIndex = field(hex, textSchema, "font_index");
                int capacity = source.symbolCapacity ? source.symbolCapacity : count;
                if (loaded) {
                    const qsizetype index = scene.textFields.size();
                    if (index >= loaded->textFields.size() || loaded->textFields[index].fontIndex != fontIndex)
                        return fail(QStringLiteral("Изменился состав текстовых полей. Требуется новая конфигурация ПЛИС."));
                    if (source.symbolCapacity && source.symbolCapacity != loaded->textFields[index].capacity)
                        return fail(QStringLiteral("Изменилось число позиций SYMBOLs. Экспортируйте новый tube_config_pkg.sv."));
                    capacity = loaded->textFields[index].capacity;
                }
                if (count > capacity)
                    return fail(QStringLiteral("В поле отведено %1 позиций SYMBOLs, требуется %2. "
                                               "Увеличьте резерв и экспортируйте новый tube_config_pkg.sv.").arg(capacity).arg(count));
                scene.textFields.append({fontIndex, capacity});
                if (!capacity) continue;
                if (nextParameter + capacity > parameterLimit)
                    return fail(QStringLiteral("Для сцены доступно %1 слов параметров. Сократите надписи или число объектов.")
                        .arg(parameterLimit));

                const auto fontIt = document.fonts.constFind(fontIndex);
                if (fontIt == document.fonts.cend())
                    return fail(QStringLiteral("В аппаратной сцене отсутствует шрифт %1.").arg(fontIndex));
                const FpgaFont *font = &fontIt.value();
                if (loaded) {
                    const auto previous = loaded->fonts.constFind(fontIndex);
                    if (previous == loaded->fonts.cend() || previous->name != font->name || previous->size != font->size)
                        return fail(QStringLiteral("Изменился шрифт текстового поля. Загрузите сцену заново."));
                    font = &previous.value();
                }
                if (!fontBanks.contains(fontIndex)) {
                    if (font->maskData.size() > FpgaResourceLimits::fontPixels())
                        return fail(QStringLiteral("Атлас «%1», %2 пкс занимает %3 ячеек SYMBOLs из %4. "
                                                   "Уменьшите размер шрифта или сократите алфавит.")
                            .arg(font->name).arg(font->size).arg(font->maskData.size()).arg(FpgaResourceLimits::fontPixels()));
                    if (scene.memories.size() >= memoryBankCount)
                        return fail(QStringLiteral("Сцена требует более 256 банков памяти; идентификатор банка имеет 8 бит."));
                    fontBanks.insert(fontIndex, scene.memories.size());
                    scene.memories.append({FpgaMemoryKind::FontAtlas, font->maskData});
                    scene.fonts.insert(fontIndex, *font);
                    scene.schemas.insert("symbols", staticSchema);
                }
                const int memId = fontBanks.value(fontIndex);
                // Между другими этапами сохраняется каскад сцены. Повторные этапы читают тот же RAMID.
                if (scene.objects.isEmpty() || scene.objects.last().type != "symbols" || scene.objects.last().memId != memId) {
                    scene.objects.append({QStringLiteral("symbols"), false, {}, nextParameter, memId});
                    stageGlyphs.clear();
                }
                QStringList params(capacity, disabled);
                TextLayout layout;
                QString layoutError;
                if (!layoutText(characters.mid(field(hex, textSchema, "char_offset"), count), *font, &layout, &layoutError))
                    return fail(loaded ? layoutError + QStringLiteral(" Загрузите сцену с нужным алфавитом заново.") : layoutError);
                const bool enabled = field(hex, textSchema, "enb");
                const quint32 color = field(hex, textSchema, "color");
                const QPoint origin(field(hex, textSchema, "x"), field(hex, textSchema, "y"));
                for (const auto &positioned : layout.glyphs) {
                    const auto &glyph = font->glyphs[positioned.character];
                    if (!enabled || !glyph.enabled) continue;
                    const QRect rect(origin + positioned.position, QSize(glyph.width, glyph.height));
                    const QRect visible = rect.intersected(screen);
                    if (visible.isEmpty()) continue;
                    if (visible.x() > 4095 || visible.y() > 4095 || visible.width() > 4095 || visible.height() > 4095)
                        return fail(QStringLiteral("Координаты или габариты символа выходят за 12-битные поля SYMBOLs."));
                    int address = glyph.offset;
                    if (address < 0 || qint64(address) + qint64(glyph.width) * glyph.height > font->maskData.size())
                        return fail(QStringLiteral("Маска символа «%1» выходит за границы атласа.").arg(positioned.character));
                    // RTL увеличивает адрес только на видимых пикселях. При обрезке справа
                    // нужен новый шаг строки, поэтому один раз дописываем обрезанный глиф.
                    if (visible.width() != rect.width() && visible.height() > 1) {
                        auto &variants = clippedGlyphs[memId];
                        const auto key = qMakePair(positioned.character, visible.width());
                        if (!variants.contains(key)) {
                            QString &data = scene.memories[memId].data;
                            const int end = data.size() + visible.width() * glyph.height;
                            if (end > FpgaResourceLimits::fontPixels())
                                return fail(QStringLiteral("Атлас «%1» с обрезанными у края экрана символами превышает %2 ячеек SYMBOLs.")
                                    .arg(font->name).arg(FpgaResourceLimits::fontPixels()));
                            variants.insert(key, data.size());
                            for (int y = 0; y < glyph.height; ++y)
                                data.append(font->maskData.sliced(address + y * glyph.width, visible.width()));
                        }
                        address = variants.value(key);
                    }
                    if (!overlappingGlyphs) {
                        for (const auto &previous : stageGlyphs) {
                            if (previous.intersects(visible)) {
                                overlappingGlyphs = true;
                                break;
                            }
                        }
                        stageGlyphs.append(visible);
                    }
                    params[positioned.textIndex] = symbolInit(staticSchema, color, visible, address);
                }
                scene.objects.last().iparams += params;
                nextParameter += capacity;
            }
            continue;
        }

        FpgaHardwareObject object;
        object.type = source.type;
        object.leftAnchored = source.leftAnchored;
        object.iparams = source.iparams;
        if (source.type == QStringLiteral("pitch_scale") && (source.iparams.size() != 1 || !source.data.isEmpty()))
            return fail(QStringLiteral("PITCH_SCALE требует одно слово iparam и не использует растровую память."));
        if (source.type == QStringLiteral("engine_scale")) {
            if (source.iparams.size() != 1 || !source.data.isEmpty())
                return fail(QStringLiteral("ENGINE_SCALE требует одно слово iparam и не использует растровую память."));
            if (!scene.warnings.contains(QStringLiteral("Шкала тяги: рисунок приближённый по фотографиям; параметры соответствуют Python.")))
                scene.warnings.append(QStringLiteral("Шкала тяги: рисунок приближённый по фотографиям; параметры соответствуют Python."));
        }
        if (source.type == QStringLiteral("pitch_scale") && !pitchScaleWarning) {
            scene.warnings.append(QStringLiteral("Шкала тангажа: рисунок редактора и симулятора приближённый; параметры UART соответствуют Python."));
            pitchScaleWarning = true;
        }
        if (source.type == QStringLiteral("bank_scale") && (source.iparams.size() != 1 || !source.data.isEmpty()))
            return fail(QStringLiteral("BANK_SCALE требует одно слово iparam и не использует растровую память."));
        if (source.type == QStringLiteral("bank_scale"))
            BitParser::inject(object.iparams[0], BankScaleFormat::radiusOffset, 12, 0);
        if (source.type == QStringLiteral("bank_scale") && !bankScaleWarning) {
            scene.warnings.append(QStringLiteral("Шкала крена: рисунок приближённый, геометрия фиксирована в RTL; резерв [69:58] занулён согласно scale_controler_new.py."));
            bankScaleWarning = true;
        }
        if (source.type == QStringLiteral("compass_scale") && (source.iparams.size() != 1 || !source.data.isEmpty()))
            return fail(QStringLiteral("COMPASS_SCALE требует одно слово iparam и не использует растровую память."));
        if (source.type == QStringLiteral("compass_scale") && !compassScaleWarning) {
            scene.warnings.append(QStringLiteral("Шкала курса: iparam соответствует PDF; рисунок приближённый, неописанные биты занулены."));
            compassScaleWarning = true;
        }
        if (source.type == QStringLiteral("speed_scale") && document.schemas.value("speed_scale").contains("cur")) {
            if (source.iparams.size() != 3 || !source.data.isEmpty())
                return fail(QStringLiteral("SPEEDSCALE требует три слова iparam без data."));
            scene.warnings.append(QStringLiteral("Шкала скорости: параметры соответствуют scale_controler_new.py; рисунок приближённый, RTL шкалы не приложен."));
        } else if (source.type == QStringLiteral("RibonScale") || source.type == QStringLiteral("speed_scale")) {
            // Старые XML с одним init также отправляются как трёхсловная заглушка.
            object.iparams = FpgaScalePlaceholder::parameters(firstScale);
            if (firstScale)
                scene.warnings.append(QStringLiteral("Шкалы скорости передаются временными заглушками из трёх слов; симулятор их не отображает."));
            firstScale = false;
        }
        object.startParamIndex = nextParameter;
        if (source.type != QStringLiteral("layer3d")) {
            if (nextParameter + object.iparams.size() > 65536)
                return fail(QStringLiteral("Сцена требует более 65536 слов параметров; индекс параметра имеет 16 бит."));
            nextParameter += object.iparams.size();
        }
        if (source.type == "staticgroup" || source.type == "rotationobject") {
            if (source.type == "staticgroup" && source.iparams.size() > FpgaResourceLimits::staticParameters())
                return fail(QStringLiteral("Статическое изображение содержит более %1 слов init. Разделите его на части.").arg(FpgaResourceLimits::staticParameters()));
            if (scene.memories.size() >= memoryBankCount)
                return fail(QStringLiteral("Сцена требует более 256 банков памяти; идентификатор банка имеет 8 бит."));
            if (source.type == "staticgroup" && source.data.size() > memoryCapacity)
                return fail(QStringLiteral("Статическая маска занимает более %1 адресуемых ячеек.").arg(memoryCapacity));
            if (source.type == "staticgroup") {
                for (const auto &hex : source.iparams) {
                    if (!field(hex, staticSchema, "enb"))
                        continue;
                    const qint64 end = field(hex, staticSchema, "addr")
                        + qint64(field(hex, staticSchema, "w")) * field(hex, staticSchema, "h");
                    if (end > source.data.size() || end > memoryCapacity)
                        return fail(QStringLiteral("Растр статического объекта выходит за границы адресуемой памяти или <data>."));
                }
            }
            object.memId = scene.memories.size();
            scene.memories.append({source.type == "staticgroup" ? FpgaMemoryKind::StaticMask : FpgaMemoryKind::RotationTiles, source.data});
        }
        scene.objects.append(object);
    }
    if (loaded && scene.textFields.size() != loaded->textFields.size())
        return fail(QStringLiteral("Изменился состав текстовых полей. Требуется новая конфигурация ПЛИС."));
    if (!scene.fonts.isEmpty() && nextParameter > parameterLimit)
        return fail(QStringLiteral("Для сцены доступно %1 слов параметров. Сократите надписи или число объектов.")
            .arg(parameterLimit));
    if (overlappingGlyphs)
        scene.warnings.append(QStringLiteral("Прямоугольники символов пересекаются. RTL SYMBOLs читает только одну маску на пиксель внутри этапа."));
    return scene;
}
