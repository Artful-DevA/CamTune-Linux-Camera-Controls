// SPDX-License-Identifier: GPL-3.0-or-later
#include "FunAssets.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontMetricsF>
#include <QFileInfo>
#include <QImageReader>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>

#include <cmath>

namespace app::fun {

namespace {

QString tr(const char *s) { return QCoreApplication::translate("FunAssets", s); }

QImage drawBackground(const QString &id, int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QRandomGenerator rng(1234);
    if (id == QLatin1String("studio")) {
        QRadialGradient g(QPointF(w * 0.5, h * 0.45), w * 0.7);
        g.setColorAt(0, QColor(0x74, 0x78, 0x82));
        g.setColorAt(1, QColor(0x22, 0x24, 0x29));
        p.fillRect(img.rect(), g);
    } else if (id == QLatin1String("sunset")) {
        QLinearGradient sky(0, 0, 0, h);
        sky.setColorAt(0, QColor(0x2b, 0x1b, 0x5a));
        sky.setColorAt(0.45, QColor(0xe0, 0x4f, 0x7a));
        sky.setColorAt(0.75, QColor(0xff, 0xa9, 0x4d));
        sky.setColorAt(1, QColor(0xff, 0xd8, 0x7a));
        p.fillRect(img.rect(), sky);
        QRadialGradient sun(QPointF(w * 0.62, h * 0.66), h * 0.2);
        sun.setColorAt(0, QColor(0xff, 0xf6, 0xc8));
        sun.setColorAt(0.6, QColor(0xff, 0xd0, 0x70));
        sun.setColorAt(1, QColor(0xff, 0xb0, 0x60, 0));
        p.fillRect(img.rect(), sun);
        for (int layer = 0; layer < 3; ++layer) {
            QPainterPath hills;
            hills.moveTo(0, h);
            const double base = h * (0.74 + layer * 0.08);
            for (int x = 0; x <= w; x += w / 24)
                hills.lineTo(x, base - std::sin(x * 0.004 + layer * 2.1) * h * 0.05 - layer * 4);
            hills.lineTo(w, h);
            hills.closeSubpath();
            p.fillPath(hills, QColor::fromRgb(0x5a - layer * 18, 0x24 - layer * 6, 0x5c - layer * 14));
        }
    } else if (id == QLatin1String("ocean")) {
        QLinearGradient sky(0, 0, 0, h * 0.6);
        sky.setColorAt(0, QColor(0x5d, 0xb4, 0xf0));
        sky.setColorAt(1, QColor(0xcf, 0xec, 0xff));
        p.fillRect(QRect(0, 0, w, int(h * 0.6)), sky);
        QLinearGradient sea(0, h * 0.6, 0, h);
        sea.setColorAt(0, QColor(0x1f, 0x8f, 0xc8));
        sea.setColorAt(1, QColor(0x0b, 0x45, 0x7a));
        p.fillRect(QRect(0, int(h * 0.6), w, h - int(h * 0.6)), sea);
        p.setPen(QPen(QColor(255, 255, 255, 70), 3));
        for (int i = 0; i < 60; ++i) {
            const double y = h * 0.62 + rng.bounded(int(h * 0.36));
            const double x = rng.bounded(w);
            p.drawLine(QPointF(x, y), QPointF(x + 40 + rng.bounded(80), y));
        }
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 5; ++i) {
            p.setBrush(QColor(255, 255, 255, 200));
            const double cx = rng.bounded(w), cy = h * 0.12 + rng.bounded(int(h * 0.25));
            for (int k = 0; k < 4; ++k)
                p.drawEllipse(QPointF(cx + k * 45, cy + (k % 2) * 10), 60, 30);
        }
    } else if (id == QLatin1String("bokeh")) {
        QLinearGradient g(0, 0, w, h);
        g.setColorAt(0, QColor(0x1a, 0x10, 0x2c));
        g.setColorAt(1, QColor(0x0c, 0x1c, 0x2e));
        p.fillRect(img.rect(), g);
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 90; ++i) {
            const double r = 20 + rng.bounded(110);
            QColor c = QColor::fromHsv(20 + rng.bounded(60) + (rng.bounded(3) == 0 ? 180 : 0), 150, 255,
                                       25 + rng.bounded(70));
            QRadialGradient b(QPointF(rng.bounded(w), rng.bounded(h)), r);
            b.setColorAt(0, c);
            b.setColorAt(0.85, c);
            b.setColorAt(1, QColor(c.red(), c.green(), c.blue(), 0));
            p.setBrush(b);
            p.drawEllipse(b.center(), r, r);
        }
    } else if (id == QLatin1String("pastel")) {
        p.fillRect(img.rect(), QColor(0xfb, 0xf3, 0xf8));
        const QColor blobs[] = {QColor(0xff, 0xc4, 0xdc), QColor(0xb8, 0xf0, 0xdc), QColor(0xd4, 0xc8, 0xff),
                                QColor(0xff, 0xe7, 0xb0)};
        for (int i = 0; i < 12; ++i) {
            const double r = h * (0.18 + rng.bounded(30) / 100.0);
            QColor c = blobs[i % 4];
            QRadialGradient b(QPointF(rng.bounded(w), rng.bounded(h)), r);
            b.setColorAt(0, c);
            b.setColorAt(1, QColor(c.red(), c.green(), c.blue(), 0));
            p.fillRect(img.rect(), b);
        }
    } else if (id == QLatin1String("bookshelf")) {
        p.fillRect(img.rect(), QColor(0x4a, 0x30, 0x20));
        const int shelves = 4;
        const int shelfH = h / shelves;
        for (int s = 0; s < shelves; ++s) {
            const int y0 = s * shelfH;
            p.fillRect(QRect(0, y0, w, shelfH), QColor(0x3a, 0x24, 0x16));
            int x = 10;
            while (x < w - 20) {
                const int bw = 22 + rng.bounded(30);
                const int bh = int(shelfH * (0.6 + rng.bounded(30) / 100.0));
                QColor c = QColor::fromHsv(rng.bounded(360), 90 + rng.bounded(100), 110 + rng.bounded(110));
                p.fillRect(QRect(x, y0 + shelfH - 22 - bh, bw, bh), c);
                p.fillRect(QRect(x, y0 + shelfH - 22 - bh + bh / 6, bw, 5), c.lighter(140));
                p.fillRect(QRect(x + bw - 3, y0 + shelfH - 22 - bh, 3, bh), c.darker(140));
                x += bw + 2 + (rng.bounded(9) == 0 ? 40 : 0);
            }
            QLinearGradient plank(0, y0 + shelfH - 22, 0, y0 + shelfH);
            plank.setColorAt(0, QColor(0x8a, 0x5c, 0x38));
            plank.setColorAt(1, QColor(0x5c, 0x3a, 0x22));
            p.fillRect(QRect(0, y0 + shelfH - 22, w, 22), plank);
        }
    } else { // space
        p.fillRect(img.rect(), QColor(0x05, 0x06, 0x14));
        QRadialGradient neb(QPointF(w * 0.3, h * 0.4), w * 0.5);
        neb.setColorAt(0, QColor(0x5a, 0x2a, 0x8a, 120));
        neb.setColorAt(1, QColor(0x05, 0x06, 0x14, 0));
        p.fillRect(img.rect(), neb);
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 700; ++i) {
            const int a = 80 + rng.bounded(175);
            p.setBrush(QColor(255, 255, 255, a));
            const double r = rng.bounded(10) == 0 ? 2.2 : 1.1;
            p.drawEllipse(QPointF(rng.bounded(w), rng.bounded(h)), r, r);
        }
        QRadialGradient planet(QPointF(w * 0.78, h * 0.3), h * 0.18);
        planet.setColorAt(0, QColor(0xff, 0xb3, 0x6b));
        planet.setColorAt(1, QColor(0x9a, 0x3a, 0x1a));
        p.setBrush(planet);
        p.drawEllipse(QPointF(w * 0.8, h * 0.32), h * 0.16, h * 0.16);
        p.setPen(QPen(QColor(0xff, 0xdd, 0xaa, 160), 6));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(w * 0.8, h * 0.32), h * 0.27, h * 0.06);
    }
    return img;
}

QString kindDirName(Library kind)
{
    switch (kind) {
    case Library::Backgrounds: return QStringLiteral("backgrounds");
    case Library::Overlays: return QStringLiteral("overlays");
    case Library::Looks: return QStringLiteral("looks");
    }
    return QString();
}

QStringList kindFilters(Library kind)
{
    if (kind == Library::Looks)
        return {QStringLiteral("*.cube"), QStringLiteral("*.CUBE")};
    return {QStringLiteral("*.png"), QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"), QStringLiteral("*.webp"),
            QStringLiteral("*.bmp"), QStringLiteral("*.PNG"), QStringLiteral("*.JPG"), QStringLiteral("*.JPEG")};
}

QString dataRoot()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.local/share");
    return base + QStringLiteral("/CamTune");
}

} // namespace

QList<Item> builtinBackgrounds()
{
    return {{QStringLiteral("studio"), tr("Studio")},     {QStringLiteral("sunset"), tr("Sunset")},
            {QStringLiteral("ocean"), tr("Seaside")},     {QStringLiteral("bokeh"), tr("Lights")},
            {QStringLiteral("pastel"), tr("Pastel")},     {QStringLiteral("bookshelf"), tr("Bookshelf")},
            {QStringLiteral("space"), tr("Outer Space")}};
}

QString builtinBackgroundPath(const QString &id)
{
    const QString dir = dataRoot() + QStringLiteral("/builtin-backgrounds");
    QDir().mkpath(dir);
    // Versioned name so improved artwork replaces old renders.
    const QString path = dir + QLatin1Char('/') + id + QStringLiteral("-v1.png");
    if (!QFileInfo::exists(path))
        drawBackground(id, 1920, 1080).save(path, "PNG");
    return path;
}

QImage builtinBackgroundPreview(const QString &id, int width, int height)
{
    // Drawn at full size and scaled, so the thumbnail matches the real thing.
    return drawBackground(id, 1920, 1080).scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QString builtinBackgroundId(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.absolutePath() != QFileInfo(dataRoot() + QStringLiteral("/builtin-backgrounds")).absoluteFilePath())
        return {};
    QString base = fi.completeBaseName();
    const int dash = base.lastIndexOf(QLatin1Char('-'));
    return dash > 0 ? base.left(dash) : base;
}

QString libraryDir(Library kind)
{
    const QString dir = dataRoot() + QLatin1Char('/') + kindDirName(kind);
    QDir().mkpath(dir);
    return dir;
}

QStringList libraryFiles(Library kind)
{
    QDir dir(libraryDir(kind));
    QStringList out;
    for (const QFileInfo &fi : dir.entryInfoList(kindFilters(kind), QDir::Files, QDir::Time | QDir::Reversed))
        out << fi.absoluteFilePath();
    return out;
}

QString importToLibrary(Library kind, const QString &sourcePath, QString *error)
{
    const QFileInfo src(sourcePath);
    if (!src.isFile()) {
        if (error)
            *error = tr("“%1” is not a file.").arg(sourcePath);
        return {};
    }
    if (src.size() > 64ll * 1024 * 1024) {
        if (error)
            *error = tr("“%1” is too large (over 64 MB).").arg(src.fileName());
        return {};
    }
    if (kind != Library::Looks) {
        QImageReader reader(sourcePath);
        if (!reader.canRead()) {
            if (error)
                *error = tr("“%1” is not an image CamTune can read.").arg(src.fileName());
            return {};
        }
    }
    const QString dir = libraryDir(kind);
    if (QFileInfo(src.absolutePath()) == QFileInfo(dir))
        return src.absoluteFilePath(); // already in the library
    QString base = src.completeBaseName();
    base.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 _.-]")), QStringLiteral("_"));
    if (base.isEmpty())
        base = QStringLiteral("item");
    const QString suffix = src.suffix().toLower();
    QString target = dir + QLatin1Char('/') + base + QLatin1Char('.') + suffix;
    for (int n = 2; QFileInfo::exists(target); ++n)
        target = dir + QLatin1Char('/') + base + QStringLiteral(" (%1).").arg(n) + suffix;
    if (!QFile::copy(sourcePath, target)) {
        if (error)
            *error = tr("Could not copy “%1” into %2.").arg(src.fileName(), dir);
        return {};
    }
    QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return target;
}

bool inLibrary(Library kind, const QString &path)
{
    if (path.isEmpty())
        return false;
    return QFileInfo(QFileInfo(path).absolutePath()) == QFileInfo(libraryDir(kind));
}

bool removeFromLibrary(Library kind, const QString &path)
{
    return inLibrary(kind, path) && QFile::remove(path);
}

QString filterName(cam::FunFilter f)
{
    using F = cam::FunFilter;
    switch (f) {
    case F::None: return tr("None");
    case F::Mono: return tr("Black & White");
    case F::Sepia: return tr("Sepia");
    case F::OldFilm: return tr("Old Film");
    case F::Comic: return tr("Comic");
    case F::Sketch: return tr("Sketch");
    case F::Neon: return tr("Neon");
    case F::Pixel: return tr("Pixel Art");
    case F::Thermal: return tr("Thermal");
    case F::NightVision: return tr("Night Vision");
    case F::Glitch: return tr("Glitch");
    case F::Negative: return tr("Negative");
    case F::BigHead: return tr("Big Head");
    case F::TinyHead: return tr("Tiny Head");
    case F::Swirl: return tr("Swirl");
    case F::Funhouse: return tr("Funhouse");
    case F::MirrorTwin: return tr("Mirror Twin");
    case F::Squish: return tr("Squish");
    case F::CustomLook: return tr("Custom Look");
    case F::Vivid: return tr("Vivid");
    case F::Warm: return tr("Warm");
    case F::Cool: return tr("Cool");
    case F::Matte: return tr("Matte");
    case F::Cinematic: return tr("Cinematic");
    case F::Noir: return tr("Noir");
    case F::Airy: return tr("Bright & Airy");
    case F::SoftGlow: return tr("Soft Glow");
    case F::Vintage: return tr("Vintage");
    case F::Halftone: return tr("Halftone");
    case F::Count: break;
    }
    return QString();
}

std::shared_ptr<cam::RgbaImage> toRgba(const QImage &image, int maxDimension)
{
    if (image.isNull())
        return nullptr;
    QImage img = image;
    if (img.width() > maxDimension || img.height() > maxDimension)
        img = img.scaled(maxDimension, maxDimension, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    img = img.convertToFormat(QImage::Format_ARGB32);
    auto out = std::make_shared<cam::RgbaImage>();
    out->width = img.width();
    out->height = img.height();
    out->pixels.resize(size_t(img.width()) * img.height());
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        std::copy(row, row + img.width(), out->pixels.begin() + ptrdiff_t(y) * img.width());
    }
    return out;
}

QList<Item> seasonalItems()
{
    return {{QStringLiteral("lights"), tr("Holiday Lights")},   {QStringLiteral("snow"), tr("Gentle Snowfall")},
            {QStringLiteral("leaves"), tr("Autumn Leaves")},    {QStringLiteral("confetti"), tr("New Year Confetti")},
            {QStringLiteral("blossoms"), tr("Spring Blossoms")}, {QStringLiteral("halloween"), tr("Halloween")}};
}

QList<Item> builtinFrames()
{
    return {{QString::fromLatin1(cam::kSoftFrameOverlay), tr("Soft Frame")},
            {QString::fromLatin1(cam::kVignetteOverlay), tr("Vignette")},
            {QString::fromLatin1(cam::kWindowLightOverlay), tr("Window Light")}};
}

QString seasonForDate(const QDate &d)
{
    const int m = d.month(), day = d.day();
    if ((m == 12 && day == 31) || (m == 1 && day == 1))
        return QStringLiteral("confetti");
    if (m == 12)
        return QStringLiteral("lights");
    if (m == 1 || m == 2)
        return QStringLiteral("snow");
    if (m >= 3 && m <= 5)
        return QStringLiteral("blossoms");
    if (m == 10 && day >= 15)
        return QStringLiteral("halloween");
    if (m >= 9 && m <= 11)
        return QStringLiteral("leaves");
    return QString(); // summer: nothing
}

namespace {

QFont uiFont(double pixelSize, int weight)
{
    QFont f;
    f.setPixelSize(std::max(6, int(std::lround(pixelSize))));
    f.setWeight(QFont::Weight(weight));
    f.setHintingPreference(QFont::PreferNoHinting);
    return f;
}

} // namespace

QImage renderNameTag(const QString &name, const QString &title, int height)
{
    if (name.trimmed().isEmpty() || height < 8)
        return {};
    const QFont nameFont = uiFont(height * (title.isEmpty() ? 0.42 : 0.36), QFont::DemiBold);
    const QFont titleFont = uiFont(height * 0.24, QFont::Normal);
    const QFontMetricsF nm(nameFont), tm(titleFont);
    const double pad = height * 0.28, accent = height * 0.07;
    const double textW = std::max(nm.horizontalAdvance(name.trimmed()),
                                  title.isEmpty() ? 0.0 : tm.horizontalAdvance(title.trimmed()));
    const int width = int(std::ceil(accent + pad * 2 + textW));
    QImage img(width, height, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    const double r = height * 0.12;
    QPainterPath bar;
    bar.addRoundedRect(QRectF(0, 0, width, height), r, r);
    p.fillPath(bar, QColor(16, 18, 24, 215));
    p.setClipPath(bar);
    p.fillRect(QRectF(0, 0, accent, height), QColor(0x3d, 0x8b, 0xff));
    p.setClipping(false);
    const double x = accent + pad;
    p.setPen(QColor(0xf4, 0xf4, 0xf6));
    p.setFont(nameFont);
    if (title.isEmpty()) {
        p.drawText(QRectF(x, 0, textW + 2, height), Qt::AlignVCenter | Qt::AlignLeft, name.trimmed());
    } else {
        const double total = nm.height() + tm.height() * 0.95;
        const double top = (height - total) / 2;
        p.drawText(QPointF(x, top + nm.ascent()), name.trimmed());
        p.setFont(titleFont);
        p.setPen(QColor(0xb8, 0xbc, 0xc8));
        p.drawText(QPointF(x, top + nm.height() + tm.ascent() * 0.95), title.trimmed());
    }
    return img;
}

QImage renderBadge(int kind, const QString &text, int height)
{
    if (height < 6)
        return {};
    const QFont font = uiFont(height * 0.5, QFont::DemiBold);
    const QFontMetricsF fm(font);
    const double pad = height * 0.42, dot = kind == 2 ? height * 0.34 : 0, gap = kind == 2 ? height * 0.24 : 0;
    const int width = int(std::ceil(pad * 2 + dot + gap + fm.horizontalAdvance(text)));
    QImage img(width, height, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    QPainterPath pill;
    pill.addRoundedRect(QRectF(0, 0, width, height), height / 2.0, height / 2.0);
    p.fillPath(pill, QColor(16, 18, 24, 200));
    double x = pad;
    if (kind == 2) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xf0, 0x3a, 0x3a));
        p.drawEllipse(QPointF(x + dot / 2, height / 2.0), dot / 2, dot / 2);
        x += dot + gap;
    }
    p.setPen(QColor(0xf4, 0xf4, 0xf6));
    p.setFont(font);
    p.drawText(QRectF(x, 0, width - x, height), Qt::AlignVCenter | Qt::AlignLeft, text);
    return img;
}

QImage renderGreeting(const QString &text, int height)
{
    if (text.isEmpty() || height < 8)
        return {};
    const QFont font = uiFont(height * 0.72, QFont::Bold);
    const QFontMetricsF fm(font);
    const int width = int(std::ceil(fm.horizontalAdvance(text) + height * 0.6));
    QImage img(width, height, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setFont(font);
    const QRectF box(0, 0, width, height);
    p.setPen(QColor(0, 0, 0, 120)); // soft shadow for contrast on any background
    p.drawText(box.translated(height * 0.04, height * 0.05), Qt::AlignCenter, text);
    QLinearGradient gold(0, 0, 0, height);
    gold.setColorAt(0, QColor(0xff, 0xf1, 0xb0));
    gold.setColorAt(1, QColor(0xf2, 0xb8, 0x30));
    p.setPen(QPen(QBrush(gold), 1));
    p.drawText(box, Qt::AlignCenter, text);
    return img;
}

} // namespace app::fun
