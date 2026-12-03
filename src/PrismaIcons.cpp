#include "PrismaIcons.h"

#include <QApplication>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QImageReader>
#include <QPainter>
#include <QPalette>
#include <QPixmap>

namespace {

constexpr int kRenderSize = 96;

QHash<QString, QIcon> &cache()
{
    static QHash<QString, QIcon> icons;
    return icons;
}

QImage renderSvg(const QString &name)
{
    QFile file(QStringLiteral(":/icons/%1.svg").arg(name));
    if (!file.open(QIODevice::ReadOnly))
        return {};

    QImageReader reader(&file, "svg");
    const QSize intrinsic = reader.size();
    if (intrinsic.isValid())
        reader.setScaledSize(intrinsic.scaled(kRenderSize, kRenderSize, Qt::KeepAspectRatio));
    QImage image = reader.read();
    if (image.isNull())
        return {};
    if (image.format() != QImage::Format_ARGB32_Premultiplied)
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    return image;
}

QImage tint(const QImage &source, const QColor &color)
{
    QImage out = source;
    QPainter painter(&out);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(out.rect(), color);
    painter.end();
    return out;
}

} // namespace

namespace PrismaIcons {

QIcon icon(const QString &name)
{
    const QPalette palette = QApplication::palette();
    const QColor normal = palette.color(QPalette::ButtonText);
    const QColor disabled = palette.color(QPalette::Disabled, QPalette::ButtonText);
    const QString key = name + QLatin1Char('|') + normal.name(QColor::HexArgb)
        + QLatin1Char('|') + disabled.name(QColor::HexArgb);

    const auto cached = cache().constFind(key);
    if (cached != cache().constEnd())
        return cached.value();

    const QImage base = renderSvg(name);
    if (base.isNull())
        return {};

    QIcon result;
    result.addPixmap(QPixmap::fromImage(tint(base, normal)), QIcon::Normal);
    result.addPixmap(QPixmap::fromImage(tint(base, normal)), QIcon::Active);
    result.addPixmap(QPixmap::fromImage(tint(base, disabled)), QIcon::Disabled);
    cache().insert(key, result);
    return result;
}

void clearCache()
{
    cache().clear();
}

} // namespace PrismaIcons
