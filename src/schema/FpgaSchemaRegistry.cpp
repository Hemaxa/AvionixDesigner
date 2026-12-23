// FpgaSchemaRegistry - единая точка описания XML/FPGA-схем и UI-каталога объектов.

#include "FpgaSchemaRegistry.h"
#include "fpga/model/Layer3dFormat.h"
#include "fpga/model/PitchScaleFormat.h"
#include "fpga/model/BankScaleFormat.h"
#include "fpga/model/CompassScaleFormat.h"
#include "fpga/model/EngineScaleFormat.h"
#include "fpga/model/SpeedScaleFormat.h"
#include "RibbonScaleObject.h"
#include "BitParser.h"
#include <QDomDocument>
#include <QRegularExpression>
#include <QSet>

namespace {
QString schemaLabel(const QString &name)
{
    return name == QStringLiteral("staticgroup")
        ? QStringLiteral("«Статическое изображение»") : QStringLiteral("<%1>").arg(name);
}

bool hasNonzeroBits(const QString &hex, int offset, int size)
{
    // extract() читает не более 32 бит; padding шкал может занимать 95 бит.
    for (int bit = 0; bit < size; bit += 32)
        if (BitParser::extract(hex, offset + bit, qMin(32, size - bit))) return true;
    return false;
}

QList<FpgaSchemaField> layer3dFields()
{
    return {
        {"enable", Layer3dFormat::enableOffset, 1},
        {"side", Layer3dFormat::sideOffset, 1},
        {"x", Layer3dFormat::xOffset, Layer3dFormat::coordinateBits},
        {"y", Layer3dFormat::yOffset, Layer3dFormat::coordinateBits},
        {"course", Layer3dFormat::courseOffset, Layer3dFormat::courseBits},
        {"height", Layer3dFormat::heightOffset, Layer3dFormat::heightBits},
        {"yscreen", Layer3dFormat::screenYOffset, Layer3dFormat::screenYBits},
        {"padding", Layer3dFormat::paddingOffset, Layer3dFormat::paddingBits}
    };
}

QList<FpgaSchemaField> rectangleFields()
{
    return {
        {"enb", 0, 1},
        {"color", 1, 24},
        {"colorb", 25, 24},
        {"x0", 49, 12},
        {"y0", 61, 12},
        {"w", 73, 12},
        {"h", 85, 12},
        {"a", 97, 12},
        {"padding", 109, 41}
    };
}

QList<FpgaSchemaField> rectangleAlphaFields()
{
    return {
        {"enb", 0, 1},
        {"color", 1, 24},
        {"colorb", 25, 24},
        {"alph", 49, 3},
        {"x0", 52, 12},
        {"y0", 64, 12},
        {"w", 76, 12},
        {"h", 88, 12},
        {"a", 100, 12},
        {"padding", 112, 38}
    };
}

QList<FpgaSchemaField> rotationObjectFields()
{
    return {
        {"enb", 0, 1},
        {"color", 1, 24},
        {"xrot", 25, 12},
        {"yrot", 37, 12},
        {"top", 49, 12},
        {"left", 61, 12},
        {"bottom", 73, 12},
        {"right", 85, 12},
        {"sq", 97, 8},
        {"sin", 105, 18},
        {"cos", 123, 18},
        {"padding", 141, 9}
    };
}

QList<FpgaSchemaField> staticGroupFields()
{
    return {
        {"enb", 0, 1},
        {"color", 1, 24},
        {"x", 25, 12},
        {"y", 37, 12},
        {"w", 49, 12},
        {"h", 61, 12},
        {"addr", 73, 16},
        {"padding", 89, 61}
    };
}

QList<FpgaSchemaField> aviaHorizonFields()
{
    return {
        {"enb", 0, 1},
        {"earth", 1, 24},
        {"sky", 25, 24},
        {"hline", 49, 24},
        {"width", 73, 4},
        {"xo", 77, 12},
        {"yo", 89, 12},
        {"sn", 101, 18},
        {"cs", 119, 18},
        {"padding", 137, 13}
    };
}

QList<FpgaSchemaField> dashedLineFields()
{
    return {
        {"Enable", 0, 1},
        {"Color", 1, 24},
        {"xo", 25, 12},
        {"yo", 37, 12},
        {"dt", 49, 13},
        {"a", 62, 9},
        {"b", 71, 9},
        {"StepPow", 80, 3},
        {"Length", 83, 8},
        {"Phase", 91, 8},
        {"Width", 99, 4},
        {"padding", 103, 47}
    };
}

QList<FpgaSchemaField> ribbonScaleFields()
{
    return {
        {"enable", 0, 1},
        {"color", 1, 24},
        {"left", 25, 12},
        {"right", 37, 12},
        {"top", 49, 12},
        {"bottom", 61, 12},
        {"width", 73, 4},
        {"period", 77, 8},
        {"ystart", 85, 12},
        {"padding", 97, 53}
    };
}

QList<FpgaSchemaField> pitchScaleFields()
{
    using namespace PitchScaleFormat;
    return {{"enable", enableOffset, 1}, {"scale_mode", modeOffset, 1},
        {"center_x", xOffset, coordinateBits}, {"center_y", yOffset, coordinateBits},
        {"pitch_angle", pitchOffset, angleBits}, {"rotation_angle", rotationOffset, angleBits},
        {"padding", paddingOffset, paddingBits}};
}

QList<FpgaSchemaField> bankScaleFields()
{
    using namespace BankScaleFormat;
    return {{"enable", enableOffset, 1}, {"reserved_flag", reservedFlagOffset, 1},
        {"center_x", xOffset, coordinateBits}, {"center_y", yOffset, coordinateBits},
        {"reserved_angle", reservedAngleOffset, angleBits}, {"bank_angle", bankOffset, angleBits},
        {"radius", radiusOffset, coordinateBits}, {"tick_color", tickColorOffset, colorBits},
        {"mark20_color", mark20ColorOffset, colorBits}, {"color_valid", colorValidOffset, 1},
        {"padding", paddingOffset, paddingBits}};
}

QList<FpgaSchemaField> compassScaleFields()
{
    using namespace CompassScaleFormat;
    return {{"enable", enableOffset, 1}, {"reserved", reservedOffset, reservedBits}, {"position_y", yOffset, coordinateBits},
        {"course_angle", courseOffset, courseBits}, {"color", colorOffset, colorBits},
        {"padding", paddingOffset, paddingBits}};
}

QList<FpgaSchemaField> fontGlyphFields()
{
    return {
        {"enb", 0, 1},
        {"code", 1, 16},
        {"w", 17, 12},
        {"h", 29, 12},
        {"advance", 41, 12},
        {"bearing_x", 53, 12},
        {"bearing_y", 65, 12},
        {"ascent", 77, 12},
        {"descent", 89, 12},
        {"offset", 101, 24},
        {"mask_size", 125, 12},
        {"font_index", 137, 8},
        {"padding", 145, 5}
    };
}

QList<FpgaSchemaField> textLineFields()
{
    return {
        {"enb", 0, 1},
        {"color", 1, 24},
        {"x", 25, 12},
        {"y", 37, 12},
        {"font_index", 49, 8},
        {"char_offset", 57, 16},
        {"char_count", 73, 12},
        {"padding", 85, 65}
    };
}
}

FpgaSchemaRegistry* FpgaSchemaRegistry::instance()
{
    static FpgaSchemaRegistry registry;
    return &registry;
}

void FpgaSchemaRegistry::upgradeLegacyCompassScale(QDomDocument &document) const
{
    auto schema = document.documentElement().firstChildElement("parameters").firstChildElement("compass_scale");
    auto legacy = compassScaleFields();
    legacy.removeFirst();
    legacy[0] = {"reserved", 0, 2};
    auto field = schema.firstChildElement();
    for (const auto &expected : legacy) {
        if (field.isNull() || field.tagName() != expected.name
            || field.attribute("offset").toInt() != expected.offset
            || field.attribute("size").toInt() != expected.size) return;
        field = field.nextSiblingElement();
    }
    if (!field.isNull()) return;
    const QRegularExpression wordPattern("^[0-3][0-9A-Fa-f]{37}$");
    auto objects = document.documentElement().firstChildElement("objects");
    for (auto object = objects.firstChildElement("compass_scale"); !object.isNull(); object = object.nextSiblingElement("compass_scale"))
        for (auto init = object.firstChildElement("init"); !init.isNull(); init = init.nextSiblingElement("init"))
            if (!wordPattern.match(init.text().trimmed()).hasMatch() || BitParser::extract(init.text().trimmed(), 0, 2)) return;

    // QDomDocument разделяет узлы при копировании: исходный документ вызывающего не меняем.
    document = document.cloneNode(true).toDocument();
    schema = document.documentElement().firstChildElement("parameters").firstChildElement("compass_scale");
    auto reserved = schema.firstChildElement();
    auto enable = document.createElement("enable"); enable.setAttribute("offset", 0); enable.setAttribute("size", 1);
    schema.insertBefore(enable, reserved);
    reserved.setAttribute("offset", 1); reserved.setAttribute("size", 1);
    objects = document.documentElement().firstChildElement("objects");
    for (auto object = objects.firstChildElement("compass_scale"); !object.isNull(); object = object.nextSiblingElement("compass_scale"))
        for (auto init = object.firstChildElement("init"); !init.isNull(); init = init.nextSiblingElement("init")) {
            QString word = init.text().trimmed(); BitParser::inject(word, 0, 1, 1);
            init.firstChild().setNodeValue(word);
        }
    const auto scene = document.documentElement().firstChildElement("editor").firstChildElement("scene");
    for (auto object = scene.firstChildElement("object"); !object.isNull(); object = object.nextSiblingElement("object"))
        if (object.attribute("type") == "compass_scale" && !object.firstChildElement("parameters").isNull())
            object.firstChildElement("parameters").setAttribute("enabled", "true");
}

void FpgaSchemaRegistry::upgradeLegacyLayer3d(QDomDocument &document) const
{
    const auto root = document.documentElement();
    const auto schema = root.firstChildElement("parameters").firstChildElement("layer3d");
    if (schema.isNull() || schema.firstChildElement().tagName() != "x") return;
    const QList<FpgaSchemaField> legacy = {
        {"x", 0, 19}, {"y", 19, 19}, {"course", 38, 19}, {"height", 57, 17},
        {"yscreen", 74, 10}, {"padding", 84, 66}
    };
    auto field = schema.firstChildElement();
    for (const auto &expected : legacy) {
        if (field.tagName() != expected.name || field.attribute("offset") != QString::number(expected.offset)
            || field.attribute("size") != QString::number(expected.size)) return;
        field = field.nextSiblingElement();
    }
    if (!field.isNull()) return;

    const auto view = root.firstChildElement("objects").firstChildElement("layer3d");
    bool left = false;
    const auto editor = root.firstChildElement("editor");
    if (!view.isNull() && !editor.isNull()) {
        auto item = editor.firstChildElement("scene").firstChildElement("object");
        while (!item.isNull() && item.attribute("type") != "layer3d") item = item.nextSiblingElement("object");
        const auto side = item.attribute("left-anchored");
        left = side == "true" || side == "1";
        if (!left && side != "false" && side != "0") return;
    }
    const auto word = Layer3dFormat::upgradeLegacyInit(view.firstChildElement("init").text().trimmed(), left);
    if (!view.isNull() && word.isEmpty()) return;

    document = document.cloneNode(true).toDocument();
    auto parameters = document.documentElement().firstChildElement("parameters");
    auto replacement = document.createElement("layer3d");
    for (const auto &definition : layer3dFields()) {
        auto node = document.createElement(definition.name);
        node.setAttribute("offset", definition.offset);
        node.setAttribute("size", definition.size);
        replacement.appendChild(node);
    }
    parameters.replaceChild(replacement, parameters.firstChildElement("layer3d"));
    if (!view.isNull()) {
        auto object = document.documentElement().firstChildElement("objects").firstChildElement("layer3d");
        auto init = document.createElement("init");
        init.appendChild(document.createTextNode(word));
        object.replaceChild(init, object.firstChildElement("init"));
    }
}

bool FpgaSchemaRegistry::validateXml(const QDomDocument &document, QString *errorMessage) const
{
    if (errorMessage) errorMessage->clear();
    auto fail = [errorMessage](const QString &message) {
        if (errorMessage) *errorMessage = message;
        return false;
    };
    const auto root = document.documentElement();
    if (root.tagName() != QStringLiteral("project")
        || root.attribute("width").toInt() <= 0 || root.attribute("height").toInt() <= 0)
        return fail(QStringLiteral("Ожидается <project> с положительными width и height."));
    const auto parameters = root.firstChildElement("parameters");
    const auto objects = root.firstChildElement("objects");
    if (parameters.isNull() || objects.isNull())
        return fail(QStringLiteral("В XML необходимы разделы <parameters> и <objects>."));
    const auto editor = root.firstChildElement("editor");
    if (!editor.isNull() && !editor.nextSiblingElement("editor").isNull())
        return fail(QStringLiteral("Повторный раздел <editor>."));
    for (auto child = root.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        if (child != parameters && child != objects && child != editor)
            return fail(QStringLiteral("Недопустимый раздел XML: <%1>.").arg(child.tagName()));
    }

    QSet<QString> schemas;
    for (auto schema = parameters.firstChildElement(); !schema.isNull(); schema = schema.nextSiblingElement()) {
        const QString name = schema.tagName();
        auto expected = fieldsForSchema(name);
        // Ранее speed_scale имел геометрическую схему RibonScale.
        if (name == "speed_scale" && !schema.firstChildElement("left").isNull()) expected = ribbonScaleFields();
        if (expected.isEmpty() || schemas.contains(name))
            return fail(QStringLiteral("Неизвестная или повторная схема %1.").arg(schemaLabel(name)));
        schemas.insert(name);
        auto field = schema.firstChildElement();
        for (const auto &definition : expected) {
            if (field.isNull() || field.tagName() != definition.name
                || field.attribute("offset").toInt() != definition.offset
                || field.attribute("size").toInt() != definition.size)
                return fail(QStringLiteral("Схема %1 не соответствует формату: ожидается %2 (offset=%3, size=%4).")
                    .arg(schemaLabel(name), definition.name).arg(definition.offset).arg(definition.size));
            field = field.nextSiblingElement();
        }
        if (!field.isNull())
            return fail(QStringLiteral("Лишний параметр в схеме %1: %2.").arg(schemaLabel(name), field.tagName()));
    }

    const QRegularExpression initPattern(QStringLiteral("^[0-3][0-9A-Fa-f]{37}$"));
    int layerCount = 0;
    for (auto object = objects.firstChildElement(); !object.isNull(); object = object.nextSiblingElement()) {
        const QString name = object.tagName();
        if (!schemas.contains(name))
            return fail(QStringLiteral("Неизвестный тип объекта или отсутствует схема: %1.").arg(schemaLabel(name)));
        if (name == QStringLiteral("layer3d") && ++layerCount > 1)
            return fail(QStringLiteral("В проекте допускается только один layer3d."));
        if (object.firstChildElement("init").isNull())
            return fail(QStringLiteral("У объекта %1 отсутствует <init>.").arg(schemaLabel(name)));
        if (name == "layer3d" && (!object.firstChildElement("init").nextSiblingElement("init").isNull()
            || !Layer3dFormat::isValidInit(object.firstChildElement("init").text().trimmed())))
            return fail(QStringLiteral("3D-вид требует одно слово init из 19 байт с нулевыми битами [151:86]."));
        const auto speedSchema = parameters.firstChildElement("speed_scale");
        if (name == "speed_scale" && !speedSchema.firstChildElement("cur").isNull()) {
            QStringList words;
            for (auto init = object.firstChildElement("init"); !init.isNull(); init = init.nextSiblingElement("init")) words.append(init.text().trimmed());
            RibbonScaleObject scale;
            if (!scale.parseWords(words)) return fail(QStringLiteral("SPEEDSCALE требует три слова init с допустимыми параметрами Python и нулевым резервом."));
            if (!object.firstChildElement("data").isNull()) return fail(QStringLiteral("SPEEDSCALE не использует растровую память data."));
        }
        if ((name == "pitch_scale" || name == "bank_scale" || name == "compass_scale" || name == "engine_scale")
            && !object.firstChildElement("init").nextSiblingElement("init").isNull())
            return fail(QStringLiteral("%1 должен содержать одно 150-битное слово init.").arg(name.toUpper()));
        for (auto child = object.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
            const QString tag = child.tagName();
            if (tag == QStringLiteral("init")) {
                if (name != "layer3d" && !initPattern.match(child.text().trimmed()).hasMatch())
                    return fail(QStringLiteral("Некорректное 150-битное слово <init> объекта %1.").arg(schemaLabel(name)));
                if (name == "pitch_scale") {
                    const auto hex = child.text().trimmed();
                    const int pitch = BitParser::extractSigned(hex, PitchScaleFormat::pitchOffset, PitchScaleFormat::angleBits);
                    const int rotation = BitParser::extractSigned(hex, PitchScaleFormat::rotationOffset, PitchScaleFormat::angleBits);
                    if (pitch < -90 * 128 || pitch > 90 * 128 || rotation < -180 * 128 || rotation > 180 * 128)
                        return fail(QStringLiteral("Углы PITCH_SCALE выходят за диапазоны Python: тангаж ±90°, поворот ±180°."));
                    if (hasNonzeroBits(hex, PitchScaleFormat::paddingOffset, PitchScaleFormat::paddingBits))
                        return fail(QStringLiteral("Резервные биты PITCH_SCALE должны быть нулевыми."));
                }
                if (name == "bank_scale") {
                    const auto hex = child.text().trimmed();
                    const int bank = BitParser::extractSigned(hex, BankScaleFormat::bankOffset, BankScaleFormat::angleBits);
                    if (bank < -180 * 128 || bank > 180 * 128)
                        return fail(QStringLiteral("Крен BANK_SCALE выходит за диапазон Python: ±180°."));
                    if (BitParser::extract(hex, BankScaleFormat::reservedFlagOffset, 1)
                        || BitParser::extract(hex, BankScaleFormat::reservedAngleOffset, BankScaleFormat::angleBits)
                        || BitParser::extract(hex, BankScaleFormat::paddingOffset, BankScaleFormat::paddingBits))
                        return fail(QStringLiteral("Резервные биты BANK_SCALE должны быть нулевыми."));
                }
                if (name == "engine_scale") {
                    using namespace EngineScaleFormat;
                    const auto hex = child.text().trimmed();
                    const int count = BitParser::extract(hex, countOffset, 2) + 1;
                    if (BitParser::extract(hex, captionOffset, 8) > 5
                        || (BitParser::extract(hex, maskOffset, 4) >> count)
                        || hasNonzeroBits(hex, reservedOffset, 16) || hasNonzeroBits(hex, paddingOffset, paddingBits))
                        return fail(QStringLiteral("Некорректные флаги, подпись или резервные биты ENGINE_SCALE."));
                }
                if (name == "compass_scale") {
                    const auto hex = child.text().trimmed();
                    if (hasNonzeroBits(hex, CompassScaleFormat::reservedOffset, CompassScaleFormat::reservedBits)
                        || hasNonzeroBits(hex, CompassScaleFormat::paddingOffset, CompassScaleFormat::paddingBits))
                        return fail(QStringLiteral("Неописанные биты COMPASS_SCALE должны быть нулевыми."));
                }
            } else if (tag == QStringLiteral("data")) {
                if (name != "staticgroup" && name != "rotationobject" && name != "font" && name != "text")
                    return fail(QStringLiteral("Объект %1 не поддерживает <data>.").arg(schemaLabel(name)));
            } else if (name != QStringLiteral("font") || tag != QStringLiteral("kerning")) {
                return fail(QStringLiteral("Недопустимый элемент <%1> в объекте %2.").arg(tag, schemaLabel(name)));
            }
        }
    }
    return true;
}

QList<FpgaSchemaField> FpgaSchemaRegistry::fieldsForSchema(const QString &schemaName) const
{
    if (schemaName == "layer3d")
        return layer3dFields();
    if (schemaName == "rectangle")
        return rectangleFields();
    if (schemaName == "rectangle_a")
        return rectangleAlphaFields();
    if (schemaName == "rotationobject")
        return rotationObjectFields();
    if (schemaName == "staticgroup")
        return staticGroupFields();
    if (schemaName == "aviahorizont")
        return aviaHorizonFields();
    if (schemaName == "dashline")
        return dashedLineFields();
    if (schemaName == "speed_scale") {
        QList<FpgaSchemaField> fields;
        for (const auto &f : SpeedScaleFormat::fields()) fields.append({f.key, f.offset, f.bits});
        return fields;
    }
    if (schemaName == "RibonScale")
        return ribbonScaleFields();
    if (schemaName == "pitch_scale")
        return pitchScaleFields();
    if (schemaName == "bank_scale")
        return bankScaleFields();
    if (schemaName == "engine_scale") {
        using namespace EngineScaleFormat;
        return {{"enable", enableOffset, 1}, {"engine_count", countOffset, 2}, {"engine_mask", maskOffset, 4},
            {"panel_x", xOffset, 12}, {"panel_y", yOffset, 12}, {"reserved", reservedOffset, 16}, {"caption", captionOffset, 8},
            {"engine_1", valuesOffset, 8}, {"engine_2", valuesOffset + 8, 8}, {"engine_3", valuesOffset + 16, 8},
            {"engine_4", valuesOffset + 24, 8}, {"padding", paddingOffset, paddingBits}};
    }
    if (schemaName == "compass_scale")
        return compassScaleFields();
    if (schemaName == "font")
        return fontGlyphFields();
    if (schemaName == "text")
        return textLineFields();
    return {};
}

ParamSchema FpgaSchemaRegistry::buildSchema(const QString &schemaName) const
{
    ParamSchema schema;
    const auto fields = fieldsForSchema(schemaName);
    for (const auto &field : fields) {
        schema.insert(field.name, {field.offset, field.size});
    }
    return schema;
}

QStringList FpgaSchemaRegistry::orderedSchemaNames() const
{
    return {"layer3d", "rectangle", "rectangle_a", "rotationobject", "staticgroup", "aviahorizont", "dashline", "RibonScale", "speed_scale", "pitch_scale", "bank_scale", "engine_scale", "compass_scale", "font", "text"};
}

QStringList FpgaSchemaRegistry::defaultSchemaNames() const
{
    return orderedSchemaNames();
}

QList<EditorObjectDescriptor> FpgaSchemaRegistry::editorObjectCatalog() const
{
    return {
        {"rectangle", QStringLiteral("Прямоугольник"), QStringLiteral(":/icons/icons/library/rectangle.svg"), true, true},
        {"dashline", QStringLiteral("Штриховая линия"), QStringLiteral(":/icons/icons/library/dashedline.svg"), true, true},
        {"speed_scale", QStringLiteral("Шкала скорости"), QStringLiteral(":/icons/icons/library/speedscale.svg"), true, true},
        {"pitch_scale", QStringLiteral("Шкала тангажа"), QStringLiteral(":/icons/icons/library/pitchscale.svg"), true, true},
        {"bank_scale", QStringLiteral("Шкала крена"), QStringLiteral(":/icons/icons/library/rollscale.svg"), true, true},
        {"engine_scale", QStringLiteral("Шкала тяги"), QStringLiteral(":/icons/icons/library/enginescale.svg"), true, true},
        {"compass_scale", QStringLiteral("Шкала курса"), QStringLiteral(":/icons/icons/library/compassscale.svg"), true, true},
        {"aviahorizont", QStringLiteral("Авиагоризонт"), QStringLiteral(":/icons/icons/library/aviahorizon.svg"), true, true},
        {"layer3d", QStringLiteral("3D вид"), QStringLiteral(":/icons/icons/library/three-d-view.svg"), true, true},
        {"text", QStringLiteral("Текст"), QStringLiteral(":/icons/icons/library/text.svg"), true, true},
        {"staticgroup", QStringLiteral("Статическое изображение"), QStringLiteral(":/icons/icons/library/static-image.svg"), false, false},
        {"rotationobject", QStringLiteral("Вращающееся изображение"), QStringLiteral(":/icons/icons/library/rotating-image.svg"), false, false}
    };
}

QString FpgaSchemaRegistry::creationShortcut(const QString &typeName) const
{
    static const QMap<QString, int> digits{{"rectangle", 1}, {"dashline", 2}, {"speed_scale", 3},
        {"pitch_scale", 4}, {"bank_scale", 5}, {"compass_scale", 6}, {"aviahorizont", 7},
        {"layer3d", 8}, {"text", 9}, {"engine_scale", 0}};
    return digits.contains(typeName) ? QStringLiteral("Alt+%1").arg(digits.value(typeName)) : QString();
}
