#include "PrismaIcons.h"

#include <QApplication>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QSvgRenderer>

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

    // QSvgRenderer em vez de QImageReader: o renderer vem do Qt6::Svg linkado
    // no binário, sem depender do plugin de imageformats em tempo de execução.
    QSvgRenderer renderer(file.readAll());
    if (!renderer.isValid()) {
        qWarning("PrismaIcons: SVG inválido: %s", qPrintable(name));
        return {};
    }

    QImage image(kRenderSize, kRenderSize, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    renderer.render(&painter);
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
