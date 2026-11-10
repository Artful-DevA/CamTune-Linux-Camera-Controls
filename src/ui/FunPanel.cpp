// SPDX-License-Identifier: GPL-3.0-or-later
#include "FunPanel.h"

#include "Icons.h"
#include "Widgets.h"
#include "app/CameraController.h"
#include "app/FunAssets.h"
#include "app/ImageUtil.h"
#include "core/Fun.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ui {

namespace {

using cam::FunFilter;

constexpr int kThumbW = 88, kThumbH = 50;

QString filterId(FunFilter f) { return QStringLiteral("f:%1").arg(int(f)); }
QString lookId(const QString &path) { return QStringLiteral("look:") + path; }

// A cheerful sample scene whose face sits where the renderer assumes a head
// when no person detection is used, so thumbnails show each effect.
QImage sampleScene(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient sky(0, 0, 0, h);
    sky.setColorAt(0, QColor(0x6c, 0xb8, 0xf2));
    sky.setColorAt(0.7, QColor(0xd8, 0xef, 0xff));
    p.fillRect(img.rect(), sky);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x5c, 0xb8, 0x5c));
    p.drawRect(QRectF(0, h * 0.72, w, h * 0.28));
    p.setBrush(QColor(0xff, 0xd5, 0x4a));
    p.drawEllipse(QPointF(w * 0.86, h * 0.18), h * 0.1, h * 0.1);
    // Tree
    p.setBrush(QColor(0x7a, 0x52, 0x30));
    p.drawRect(QRectF(w * 0.12, h * 0.5, w * 0.025, h * 0.25));
    p.setBrush(QColor(0x2f, 0x8f, 0x3f));
    p.drawEllipse(QPointF(w * 0.135, h * 0.45), h * 0.14, h * 0.14);
    // Person (head where the renderer's default head is)
    const double hw = h * 0.32, top = h * 0.18, cx = w * 0.5;
    p.setBrush(QColor(0xe8, 0x5a, 0x3a));
    p.drawRoundedRect(QRectF(cx - hw * 1.1, top + hw * 1.05, hw * 2.2, h), hw * 0.4, hw * 0.4);
    p.setBrush(QColor(0xf2, 0xc4, 0x9c));
    p.drawEllipse(QRectF(cx - hw / 2, top, hw, hw * 1.15));
    p.setBrush(QColor(0x5a, 0x34, 0x1c));
    QPainterPath hair;
    hair.moveTo(cx - hw / 2, top + hw * 0.45);
    hair.cubicTo(cx - hw / 2, top - hw * 0.12, cx + hw / 2, top - hw * 0.12, cx + hw / 2, top + hw * 0.45);
    hair.cubicTo(cx + hw * 0.2, top + hw * 0.18, cx - hw * 0.2, top + hw * 0.18, cx - hw / 2, top + hw * 0.45);
    p.drawPath(hair);
    p.setBrush(QColor(0x20, 0x20, 0x28));
    p.drawEllipse(QPointF(cx - hw * 0.17, top + hw * 0.55), hw * 0.06, hw * 0.07);
    p.drawEllipse(QPointF(cx + hw * 0.17, top + hw * 0.55), hw * 0.06, hw * 0.07);
    p.setPen(QPen(QColor(0x9a, 0x30, 0x30), std::max(1.0, hw * 0.05)));
    p.setBrush(Qt::NoBrush);
    p.drawArc(QRectF(cx - hw * 0.2, top + hw * 0.62, hw * 0.4, hw * 0.25), 200 * 16, 140 * 16);
    return img;
}

QImage i420ToImage(const cam::Frame &f)
{
    QImage img(f.width, f.height, QImage::Format_RGB32);
    for (int y = 0; y < f.height; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < f.width; ++x) {
            const double Y = 1.164 * (f.plane[0][size_t(y) * f.stride[0] + x] - 16);
            const double U = f.plane[1][size_t(y / 2) * f.stride[1] + x / 2] - 128.0;
            const double V = f.plane[2][size_t(y / 2) * f.stride[2] + x / 2] - 128.0;
            auto c = [](double v) { return std::clamp(int(std::lround(v)), 0, 255); };
            row[x] = qRgb(c(Y + 1.596 * V), c(Y - 0.392 * U - 0.813 * V), c(Y + 2.017 * U));
        }
    }
    return img;
}

QIcon filterThumbnail(FunFilter filter, const std::shared_ptr<cam::CubeLut> &look = nullptr)
{
    // Render at 2x for crisp tiles on high-DPI screens.
    const int w = kThumbW * 2, h = kThumbH * 2;
    static const QImage scene = sampleScene(w, h);
    cam::FramePtr frame = app::imageToI420(scene, w, h);
    if (!frame)
        return QIcon();
    auto copy = std::make_shared<cam::Frame>();
    copy->allocI420(w, h);
    for (int p = 0; p < 3; ++p) {
        const int pw = p == 0 ? w : w / 2, ph = p == 0 ? h : h / 2;
        for (int y = 0; y < ph; ++y)
            std::memcpy(copy->plane[p] + size_t(y) * copy->stride[p], frame->plane[p] + size_t(y) * frame->stride[p],
                        size_t(pw));
    }
    if (filter != FunFilter::None) {
        static cam::ThreadPool pool(1);
        cam::EffectParams e;
        e.filter = filter;
        e.filterStrength = 0.85;
        e.look = look;
        cam::FunRenderer fun;
        fun.setParams(e);
        for (int i = 0; i < 2; ++i) // animated filters settle after a frame
            fun.apply(*copy, pool, nullptr);
    }
    QPixmap pm = QPixmap::fromImage(i420ToImage(*copy));
    pm.setDevicePixelRatio(2);
    return QIcon(pm);
}

QIcon imageThumbnail(const QImage &src, bool checker)
{
    const int w = kThumbW * 2, h = kThumbH * 2;
    QPixmap pm(w, h);
    pm.fill(QColor(0x2a, 0x2a, 0x30));
    QPainter p(&pm);
    if (checker) {
        for (int y = 0; y < h; y += 10)
            for (int x = 0; x < w; x += 10)
                if (((x + y) / 10) % 2)
                    p.fillRect(x, y, 10, 10, QColor(0x36, 0x36, 0x3e));
    }
    if (!src.isNull()) {
        const QImage s = src.scaled(w - 8, h - 8, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        p.drawImage((w - s.width()) / 2, (h - s.height()) / 2, s);
    }
    p.end();
    pm.setDevicePixelRatio(2);
    return QIcon(pm);
}

QIcon noneThumbnail()
{
    const int w = kThumbW * 2, h = kThumbH * 2;
    QPixmap pm(w, h);
    pm.fill(QColor(0x2a, 0x2a, 0x30));
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(0x80, 0x80, 0x8a), 4));
    p.drawEllipse(QPointF(w / 2.0, h / 2.0), 22, 22);
    p.drawLine(QPointF(w / 2.0 - 15, h / 2.0 + 15), QPointF(w / 2.0 + 15, h / 2.0 - 15));
    p.end();
    pm.setDevicePixelRatio(2);
    return QIcon(pm);
}

QImage loadThumb(const QString &path)
{
    QImageReader r(path);
    r.setAutoTransform(true);
    const QSize s = r.size();
    if (s.isValid())
        r.setScaledSize(s.scaled(kThumbW * 2, kThumbH * 2, Qt::KeepAspectRatio));
    return r.read();
}

QPushButton *addButton(const QString &text)
{
    auto *b = new QPushButton(icons::get(icons::Name::Add), text);
    return b;
}

QWidget *buttonRow(QPushButton *button, const QString &hint = QString())
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(10, 0, 10, 6);
    v->setSpacing(4);
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 0, 0, 0);
    h->addWidget(button);
    h->addStretch(1);
    v->addLayout(h);
    if (!hint.isEmpty()) {
        auto *l = hintLabel(hint);
        l->setWordWrap(true);
        v->addWidget(l);
    }
    return w;
}

QLabel *groupLabel(const QString &text)
{
    auto *l = new QLabel(text);
    l->setObjectName(QStringLiteral("PropertyLabel"));
    l->setContentsMargins(10, 6, 10, 0);
    return l;
}

} // namespace

FunPanel::FunPanel(app::CameraController &controller, QWidget *parent) : QWidget(parent), m_controller(controller)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // --- Filters ---------------------------------------------------------
    auto *filters = new Section(tr("Filter"));
    auto *fl = filters->contentLayout();
    fl->addWidget(groupLabel(tr("Looks")));
    m_looks = new TileGrid(3, QSize(kThumbW, kThumbH));
    fl->addWidget(m_looks);
    fl->addWidget(groupLabel(tr("Silly (follows your head)")));
    m_silly = new TileGrid(3, QSize(kThumbW, kThumbH));
    fl->addWidget(m_silly);
    fl->addWidget(groupLabel(tr("My Looks")));
    m_myLooks = new TileGrid(3, QSize(kThumbW, kThumbH));
    fl->addWidget(m_myLooks);
    auto *importBtn = addButton(tr("Import Look (.cube)…"));
    fl->addWidget(buttonRow(importBtn, tr("Color looks from photo and video editors (LUT .cube files) — "
                                         "thousands are free online.")));
    m_strength = new SliderRow(tr("Strength"), 0, 1, 0.7, 0, QStringLiteral(" %"), 100);
    fl->addWidget(m_strength);
    filters->addHeaderAction(icons::get(icons::Name::Reset), tr("No filter"), [this] {
        cam::EffectParams e = m_controller.effects();
        e.filter = FunFilter::None;
        m_controller.setEffects(e);
    });
    v->addWidget(filters);

    // --- Stickers ----------------------------------------------------------
    auto *stickers = new Section(tr("Head Sticker"));
    auto *sl = stickers->contentLayout();
    m_stickers = new TileGrid(3, QSize(kThumbW, kThumbH));
    sl->addWidget(m_stickers);
    auto *stickerBtn = addButton(tr("Add Your Own Sticker…"));
    sl->addWidget(buttonRow(stickerBtn, tr("Stickers sit on top of your head and follow you. Use a PNG with a "
                                          "transparent background; its bottom edge sits on your head.")));
    m_stickerSize = new SliderRow(tr("Size"), 0.5, 2, 1, 0, QStringLiteral(" %"), 100);
    sl->addWidget(m_stickerSize);
    v->addWidget(stickers);

    // --- Overlay -----------------------------------------------------------
    auto *overlay = new Section(tr("Overlay"), false);
    auto *ol = overlay->contentLayout();
    m_overlays = new TileGrid(3, QSize(kThumbW, kThumbH));
    ol->addWidget(m_overlays);
    auto *overlayBtn = addButton(tr("Add Overlay Image…"));
    ol->addWidget(buttonRow(overlayBtn, tr("Drawn over the whole picture: frames, borders, logos. Use a PNG with "
                                          "transparency, ideally the same shape as the output (16:9).")));
    v->addWidget(overlay);
    v->addStretch(1);

    rebuildFilters();
    rebuildStickers();
    rebuildOverlays();

    auto chooseFilter = [this](TileGrid *source, const QString &id) {
        for (TileGrid *g : {m_looks, m_silly, m_myLooks})
            if (g != source)
                g->setCurrent(QString());
        cam::EffectParams e = m_controller.effects();
        if (id.startsWith(QLatin1String("look:"))) {
            e.filter = FunFilter::CustomLook;
            e.lookPath = id.mid(5).toStdString();
        } else {
            e.filter = FunFilter(id.mid(2).toInt());
        }
        if (e.filter != FunFilter::None && e.filterStrength < 0.05)
            e.filterStrength = 0.7;
        m_controller.setEffects(e);
    };
    for (TileGrid *g : {m_looks, m_silly, m_myLooks})
        connect(g, &TileGrid::chosen, this, [chooseFilter, g](const QString &id) { chooseFilter(g, id); });
    connect(m_myLooks, &TileGrid::removeRequested, this, [this](const QString &id) {
        const QString path = id.mid(5);
        if (QString::fromStdString(m_controller.effects().lookPath) == path) {
            cam::EffectParams e = m_controller.effects();
            e.filter = FunFilter::None;
            e.lookPath.clear();
            m_controller.setEffects(e);
        }
        app::fun::removeFromLibrary(app::fun::Library::Looks, path);
        rebuildFilters();
        syncFromModel();
    });
    connect(m_strength, &SliderRow::valueChanged, this, [this](double s) {
        if (m_syncing)
            return;
        cam::EffectParams e = m_controller.effects();
        e.filterStrength = s;
        m_controller.setEffects(e);
    });
    connect(importBtn, &QPushButton::clicked, this, &FunPanel::importLook);

    connect(m_stickers, &TileGrid::chosen, this, [this](const QString &id) {
        cam::EffectParams e = m_controller.effects();
        e.sticker = id.toStdString();
        m_controller.setEffects(e);
    });
    connect(m_stickers, &TileGrid::removeRequested, this, [this](const QString &id) {
        if (QString::fromStdString(m_controller.effects().sticker) == id) {
            cam::EffectParams e = m_controller.effects();
            e.sticker.clear();
            m_controller.setEffects(e);
        }
        app::fun::removeFromLibrary(app::fun::Library::Stickers, id);
        rebuildStickers();
        syncFromModel();
    });
    connect(m_stickerSize, &SliderRow::valueChanged, this, [this](double s) {
        if (m_syncing)
            return;
        cam::EffectParams e = m_controller.effects();
        e.stickerScale = s;
        m_controller.setEffects(e);
    });
    connect(stickerBtn, &QPushButton::clicked, this, &FunPanel::addSticker);

    connect(m_overlays, &TileGrid::chosen, this, [this](const QString &id) {
        cam::EffectParams e = m_controller.effects();
        e.overlayPath = id.toStdString();
        m_controller.setEffects(e);
    });
    connect(m_overlays, &TileGrid::removeRequested, this, [this](const QString &id) {
        if (QString::fromStdString(m_controller.effects().overlayPath) == id) {
            cam::EffectParams e = m_controller.effects();
            e.overlayPath.clear();
            m_controller.setEffects(e);
        }
        app::fun::removeFromLibrary(app::fun::Library::Overlays, id);
        rebuildOverlays();
        syncFromModel();
    });
    connect(overlayBtn, &QPushButton::clicked, this, &FunPanel::addOverlay);

    connect(&m_controller, &app::CameraController::effectsChanged, this, &FunPanel::syncFromModel);
    syncFromModel();
}

void FunPanel::rebuildFilters()
{
    static const FunFilter looks[] = {FunFilter::None,   FunFilter::Mono,    FunFilter::Sepia,
                                      FunFilter::OldFilm, FunFilter::Comic,  FunFilter::Sketch,
                                      FunFilter::Neon,   FunFilter::Pixel,   FunFilter::Thermal,
                                      FunFilter::NightVision, FunFilter::Glitch, FunFilter::Negative};
    static const FunFilter silly[] = {FunFilter::BigHead, FunFilter::TinyHead,   FunFilter::Swirl,
                                      FunFilter::Funhouse, FunFilter::MirrorTwin, FunFilter::Squish};
    if (!m_looks->contains(filterId(FunFilter::None))) {
        for (FunFilter f : looks)
            m_looks->addTile(filterId(f), app::fun::filterName(f),
                             f == FunFilter::None ? noneThumbnail() : filterThumbnail(f));
        for (FunFilter f : silly)
            m_silly->addTile(filterId(f), app::fun::filterName(f), filterThumbnail(f));
    }
    m_myLooks->clear();
    for (const QString &path : app::fun::libraryFiles(app::fun::Library::Looks)) {
        auto lut = std::make_shared<cam::CubeLut>();
        std::string err;
        const bool ok = cam::loadCubeLut(path.toStdString(), *lut, err);
        m_myLooks->addTile(lookId(path), QFileInfo(path).completeBaseName(),
                           ok ? filterThumbnail(FunFilter::CustomLook, lut) : noneThumbnail(), true,
                           ok ? QFileInfo(path).fileName() : QString::fromStdString(err));
    }
}

void FunPanel::rebuildStickers()
{
    m_stickers->clear();
    m_stickers->addTile(QString(), tr("None"), noneThumbnail());
    for (const auto &item : app::fun::builtinStickers())
        m_stickers->addTile(app::fun::builtinStickerRef(item.id), item.name,
                            imageThumbnail(app::fun::builtinSticker(item.id), false));
    for (const QString &path : app::fun::libraryFiles(app::fun::Library::Stickers))
        m_stickers->addTile(path, QFileInfo(path).completeBaseName(), imageThumbnail(loadThumb(path), true), true,
                            QFileInfo(path).fileName());
}

void FunPanel::rebuildOverlays()
{
    m_overlays->clear();
    m_overlays->addTile(QString(), tr("None"), noneThumbnail());
    for (const QString &path : app::fun::libraryFiles(app::fun::Library::Overlays))
        m_overlays->addTile(path, QFileInfo(path).completeBaseName(), imageThumbnail(loadThumb(path), true), true,
                            QFileInfo(path).fileName());
}

void FunPanel::syncFromModel()
{
    m_syncing = true;
    const cam::EffectParams &e = m_controller.effects();
    const QString current = e.filter == FunFilter::CustomLook ? lookId(QString::fromStdString(e.lookPath))
                                                              : filterId(e.filter);
    for (TileGrid *g : {m_looks, m_silly, m_myLooks})
        g->setCurrent(g->contains(current) ? current : QString());
    m_strength->setValue(e.filterStrength);
    m_strength->setEnabled(e.filter != FunFilter::None && e.filter != FunFilter::MirrorTwin);
    const QString sticker = QString::fromStdString(e.sticker);
    m_stickers->setCurrent(sticker);
    m_stickerSize->setValue(e.stickerScale);
    m_stickerSize->setEnabled(!sticker.isEmpty());
    m_overlays->setCurrent(QString::fromStdString(e.overlayPath));
    m_syncing = false;
}

namespace {

QString pickFile(QWidget *parent, const QString &title, const QString &filter)
{
    return QFileDialog::getOpenFileName(parent, title,
                                        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation), filter);
}

} // namespace

void FunPanel::importLook()
{
    const QString file = QFileDialog::getOpenFileName(
        this, tr("Import Look"), QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
        tr("Color looks (*.cube *.CUBE)"));
    if (file.isEmpty())
        return;
    cam::CubeLut lut;
    std::string err;
    if (!cam::loadCubeLut(file.toStdString(), lut, err)) {
        QMessageBox::warning(this, tr("Import Look"),
                             tr("“%1” can't be used: %2").arg(QFileInfo(file).fileName(), QString::fromStdString(err)));
        return;
    }
    QString error;
    const QString stored = app::fun::importToLibrary(app::fun::Library::Looks, file, &error);
    if (stored.isEmpty()) {
        QMessageBox::warning(this, tr("Import Look"), error);
        return;
    }
    rebuildFilters();
    cam::EffectParams e = m_controller.effects();
    e.filter = FunFilter::CustomLook;
    e.lookPath = stored.toStdString();
    m_controller.setEffects(e);
}

void FunPanel::addSticker()
{
    const QString file = pickFile(this, tr("Add Sticker"), tr("Images (*.png *.webp *.jpg *.jpeg *.bmp)"));
    if (file.isEmpty())
        return;
    QString error;
    const QString stored = app::fun::importToLibrary(app::fun::Library::Stickers, file, &error);
    if (stored.isEmpty()) {
        QMessageBox::warning(this, tr("Add Sticker"), error);
        return;
    }
    rebuildStickers();
    cam::EffectParams e = m_controller.effects();
    e.sticker = stored.toStdString();
    m_controller.setEffects(e);
}

void FunPanel::addOverlay()
{
    const QString file = pickFile(this, tr("Add Overlay"), tr("Images (*.png *.webp *.jpg *.jpeg *.bmp)"));
    if (file.isEmpty())
        return;
    QString error;
    const QString stored = app::fun::importToLibrary(app::fun::Library::Overlays, file, &error);
    if (stored.isEmpty()) {
        QMessageBox::warning(this, tr("Add Overlay"), error);
        return;
    }
    rebuildOverlays();
    cam::EffectParams e = m_controller.effects();
    e.overlayPath = stored.toStdString();
    m_controller.setEffects(e);
}

} // namespace ui
