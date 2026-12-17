// SPDX-License-Identifier: GPL-3.0-or-later
#include "FunPanel.h"

#include "Icons.h"
#include "Widgets.h"
#include "app/CameraController.h"
#include "app/FunAssets.h"
#include "app/ImageUtil.h"
#include "core/Fun.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRandomGenerator>
#include <QStackedWidget>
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

QIcon filterThumbnail(FunFilter filter, const std::shared_ptr<cam::CubeLut> &look = nullptr,
                      const char *overlay = nullptr, const char *seasonal = nullptr)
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
    if (filter != FunFilter::None || overlay || seasonal) {
        static cam::ThreadPool pool(1);
        cam::EffectParams e;
        e.filter = filter;
        e.filterStrength = 0.85;
        e.look = look;
        if (overlay)
            e.overlayPath = overlay;
        if (seasonal)
            e.seasonal = seasonal;
        cam::FunRenderer fun;
        fun.setParams(e);
        for (int i = 0; i < 2; ++i) // animated filters settle after a frame
            fun.apply(*copy, pool, nullptr);
    }
    QPixmap pm = QPixmap::fromImage(i420ToImage(*copy));
    pm.setDevicePixelRatio(2);
    return QIcon(pm);
}

// Illustrated tile for a seasonal decoration. The real effect is drawn to
// scale for a full-size picture, which would be invisible in a small tile.
QIcon seasonThumbnail(const QString &id)
{
    if (id == QLatin1String("lights"))
        return filterThumbnail(FunFilter::None, nullptr, nullptr, "lights");
    const int w = kThumbW * 2, h = kThumbH * 2;
    QImage img = sampleScene(w, h).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    QRandomGenerator rng(11);
    // Keep the motif off the sample face (centre top), as the real effect does.
    auto spot = [&](double &x, double &y) {
        do {
            x = rng.bounded(w);
            y = rng.bounded(h);
        } while (std::hypot(x - w / 2.0, (y - h * 0.36) * 0.8) < h * 0.3);
    };
    if (id == QLatin1String("snow")) {
        p.fillRect(img.rect(), QColor(20, 30, 60, 70));
        for (int i = 0; i < 34; ++i) {
            double x, y;
            spot(x, y);
            p.setBrush(QColor(255, 255, 255, 200 + rng.bounded(55)));
            const double r = 1.5 + rng.bounded(25) / 10.0;
            p.drawEllipse(QPointF(x, y), r, r);
        }
    } else if (id == QLatin1String("leaves")) {
        const QColor cols[] = {QColor(235, 115, 25), QColor(205, 45, 20), QColor(242, 184, 38), QColor(140, 76, 30)};
        for (int i = 0; i < 9; ++i) {
            double x, y;
            spot(x, y);
            p.save();
            p.translate(x, y);
            p.rotate(rng.bounded(360));
            p.setBrush(cols[i % 4]);
            QPainterPath leaf;
            leaf.moveTo(-9, 0);
            leaf.quadTo(0, -6, 9, 0);
            leaf.quadTo(0, 6, -9, 0);
            p.drawPath(leaf);
            p.restore();
        }
    } else if (id == QLatin1String("confetti")) {
        const QColor cols[] = {QColor(255, 64, 90), QColor(255, 205, 40), QColor(64, 190, 255),
                               QColor(100, 230, 100), QColor(205, 100, 255), Qt::white};
        for (int i = 0; i < 30; ++i) {
            double x, y;
            spot(x, y);
            p.save();
            p.translate(x, y);
            p.rotate(rng.bounded(360));
            p.setBrush(cols[i % 6]);
            p.drawRect(QRectF(-3.5, -1.6, 7, 3.2));
            p.restore();
        }
    } else if (id == QLatin1String("blossoms")) {
        for (int i = 0; i < 14; ++i) {
            double x, y;
            spot(x, y);
            p.save();
            p.translate(x, y);
            p.rotate(rng.bounded(360));
            p.setBrush(i % 2 ? QColor(255, 199, 220) : QColor(250, 158, 199));
            p.drawEllipse(QPointF(0, 0), 5, 3);
            p.restore();
        }
    } else if (id == QLatin1String("halloween")) {
        p.setPen(QPen(QColor(225, 225, 232, 220), 1.2));
        const double L = h * 0.55;
        for (int i = 0; i < 6; ++i) {
            const double a = (i + 0.15) / 5.3 * M_PI / 2;
            p.drawLine(QPointF(0, 0), QPointF(std::cos(a) * L, std::sin(a) * L));
        }
        for (int ring = 1; ring <= 4; ++ring)
            p.drawArc(QRectF(-L * ring / 4.5, -L * ring / 4.5, 2 * L * ring / 4.5, 2 * L * ring / 4.5), -90 * 16, 90 * 16);
        p.setPen(QPen(QColor(225, 225, 232), 1));
        p.drawLine(QPointF(L * 0.45, L * 0.35), QPointF(L * 0.45, L * 0.75));
        p.setPen(QPen(QColor(10, 10, 12), 1.6));
        for (int side = -1; side <= 1; side += 2)
            for (int leg = 0; leg < 4; ++leg)
                p.drawLine(QPointF(L * 0.45, L * 0.82),
                           QPointF(L * 0.45 + side * 9, L * 0.82 - 6 + leg * 4));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(10, 10, 12));
        p.drawEllipse(QPointF(L * 0.45, L * 0.84), 5, 6);
        p.drawEllipse(QPointF(L * 0.45, L * 0.75), 3.2, 3.2);
    }
    p.end();
    QPixmap pm = QPixmap::fromImage(img);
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

constexpr const char *kAddTile = "__add__";

QIcon addThumbnail()
{
    const int w = kThumbW * 2, h = kThumbH * 2;
    QPixmap pm(w, h);
    pm.fill(QColor(0x22, 0x22, 0x28));
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(0x70, 0x70, 0x7a), 2, Qt::DashLine));
    p.drawRoundedRect(QRectF(6, 6, w - 12, h - 12), 8, 8);
    p.setPen(QPen(QColor(0xa8, 0xa8, 0xb2), 5, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(w / 2.0 - 16, h / 2.0), QPointF(w / 2.0 + 16, h / 2.0));
    p.drawLine(QPointF(w / 2.0, h / 2.0 - 16), QPointF(w / 2.0, h / 2.0 + 16));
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

} // namespace

FunPanel::FunPanel(app::CameraController &controller, Page page, QWidget *parent)
    : QWidget(parent), m_controller(controller)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    if (page == Page::Filters)
        buildFiltersPage(v);
    else
        buildDecoratePage(v);
    v->addStretch(1);
    connect(&m_controller, &app::CameraController::effectsChanged, this, &FunPanel::syncFromModel);
    syncFromModel();
}

void FunPanel::buildFiltersPage(QVBoxLayout *v)
{
    auto *filters = new Section(tr("Filter"));
    auto *fl = filters->contentLayout();
    // One category at a time keeps the page short.
    m_category = new QComboBox;
    m_category->addItem(tr("Looks"));
    m_category->addItem(tr("Creative"));
    m_category->addItem(tr("Distortions"));
    m_category->addItem(tr("My Looks"));
    m_category->setItemData(2, tr("Follow your head using the local person detection"), Qt::ToolTipRole);
    m_category->setItemData(3, tr("Color looks you imported from .cube (LUT) files"), Qt::ToolTipRole);
    fl->addWidget(propertyRow(tr("Category"), m_category));
    m_grids = new QStackedWidget;
    m_looks = new TileGrid(3, QSize(kThumbW, kThumbH));
    m_creative = new TileGrid(3, QSize(kThumbW, kThumbH));
    m_silly = new TileGrid(3, QSize(kThumbW, kThumbH));
    m_myLooks = new TileGrid(3, QSize(kThumbW, kThumbH));
    for (TileGrid *g : {m_looks, m_creative, m_silly, m_myLooks})
        m_grids->addWidget(g);
    fl->addWidget(m_grids);
    m_strength = new SliderRow(tr("Strength"), 0, 1, 0.7, 0, QStringLiteral(" %"), 100);
    fl->addWidget(m_strength);
    filters->addHeaderAction(icons::get(icons::Name::Reset), tr("No filter"), [this] {
        cam::EffectParams e = m_controller.effects();
        e.filter = FunFilter::None;
        m_controller.setEffects(e);
    });
    v->addWidget(filters);
    rebuildFilters();
    showCategory(0);

    connect(m_category, qOverload<int>(&QComboBox::activated), this, &FunPanel::showCategory);
    auto chooseFilter = [this](TileGrid *source, const QString &id) {
        if (id == QLatin1String(kAddTile)) {
            syncFromModel(); // the + tile is an action, not a choice
            importLook();
            return;
        }
        for (TileGrid *g : {m_looks, m_creative, m_silly, m_myLooks})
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
    for (TileGrid *g : {m_looks, m_creative, m_silly, m_myLooks})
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
        showCategory(m_category->currentIndex());
        syncFromModel();
    });
    connect(m_strength, &SliderRow::valueChanged, this, [this](double s) {
        if (m_syncing)
            return;
        cam::EffectParams e = m_controller.effects();
        e.filterStrength = s;
        m_controller.setEffects(e);
    });
}

void FunPanel::showCategory(int index)
{
    m_category->setCurrentIndex(index);
    m_grids->setCurrentIndex(index);
    // Size to the visible grid, not the largest one.
    if (QWidget *w = m_grids->currentWidget())
        m_grids->setFixedHeight(w->sizeHint().height());
}

void FunPanel::buildDecoratePage(QVBoxLayout *v)
{
    // --- Seasonal ----------------------------------------------------------
    auto *seasonal = new Section(tr("Seasonal"));
    auto *sl = seasonal->contentLayout();
    m_seasonal = new TileGrid(3, QSize(kThumbW, kThumbH));
    m_seasonal->setToolTip(tr("Falling decorations flow around your face; now and then one drifts past."));
    sl->addWidget(m_seasonal);
    m_greeting = new QCheckBox(tr("Add “Happy New Year!”"));
    m_greetingRow = propertyRow(QString(), m_greeting);
    sl->addWidget(m_greetingRow);
    v->addWidget(seasonal);

    // --- Frame -------------------------------------------------------------
    auto *overlay = new Section(tr("Frame"));
    m_overlays = new TileGrid(3, QSize(kThumbW, kThumbH));
    overlay->contentLayout()->addWidget(m_overlays);
    v->addWidget(overlay);

    // --- Name tag and badge -------------------------------------------------
    auto *tag = new Section(tr("Name Tag and Badge"));
    auto *tl = tag->contentLayout();
    m_nameTag = new QCheckBox(tr("Show my name"));
    tl->addWidget(propertyRow(QString(), m_nameTag));
    m_tagName = new QLineEdit;
    m_tagName->setPlaceholderText(tr("Your name"));
    m_tagName->setMaxLength(60);
    tl->addWidget(propertyRow(tr("Name"), m_tagName));
    m_tagTitle = new QLineEdit;
    m_tagTitle->setPlaceholderText(tr("Title (optional)"));
    m_tagTitle->setMaxLength(60);
    tl->addWidget(propertyRow(tr("Title"), m_tagTitle));
    m_badge = new QComboBox;
    m_badge->addItem(tr("None"), 0);
    m_badge->addItem(tr("Clock"), 1);
    m_badge->addItem(tr("LIVE"), 2);
    m_badge->setItemData(2, tr("Only while the virtual camera is on"), Qt::ToolTipRole);
    m_badge->setToolTip(tr("Shown in the bottom-right corner"));
    m_badge->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_badge->setMinimumContentsLength(6);
    tl->addWidget(propertyRow(tr("Badge"), m_badge));
    v->addWidget(tag);

    rebuildOverlays();
    rebuildSeasonal();

    connect(m_overlays, &TileGrid::chosen, this, [this](const QString &id) {
        if (id == QLatin1String(kAddTile)) {
            syncFromModel();
            addOverlay();
            return;
        }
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
    connect(m_seasonal, &TileGrid::chosen, this, [this](const QString &id) {
        cam::EffectParams e = m_controller.effects();
        e.seasonal = id.toStdString();
        m_controller.setEffects(e);
    });
    connect(m_greeting, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncing)
            return;
        cam::EffectParams e = m_controller.effects();
        e.seasonalText = on;
        m_controller.setEffects(e);
    });
    auto pushTag = [this] {
        if (m_syncing)
            return;
        cam::EffectParams e = m_controller.effects();
        e.nameTag = m_nameTag->isChecked();
        e.nameTagName = m_tagName->text().toStdString();
        e.nameTagTitle = m_tagTitle->text().toStdString();
        m_controller.setEffects(e);
    };
    connect(m_nameTag, &QCheckBox::toggled, this, pushTag);
    connect(m_tagName, &QLineEdit::textEdited, this, [this, pushTag] {
        // Typing a name turns the tag on.
        if (!m_nameTag->isChecked() && !m_tagName->text().trimmed().isEmpty()) {
            QSignalBlocker b(m_nameTag);
            m_nameTag->setChecked(true);
        }
        pushTag();
    });
    connect(m_tagTitle, &QLineEdit::textEdited, this, pushTag);
    connect(m_badge, qOverload<int>(&QComboBox::activated), this, [this](int idx) {
        cam::EffectParams e = m_controller.effects();
        e.badge = m_badge->itemData(idx).toInt();
        m_controller.setEffects(e);
    });
}

void FunPanel::rebuildFilters()
{
    // Subtle, professional looks first; stylised ones under "Creative".
    static const FunFilter looks[] = {FunFilter::None,     FunFilter::Vivid,     FunFilter::Warm,
                                      FunFilter::Cool,     FunFilter::Matte,     FunFilter::Cinematic,
                                      FunFilter::Airy,     FunFilter::SoftGlow,  FunFilter::Vintage,
                                      FunFilter::Mono,     FunFilter::Noir,      FunFilter::Sepia};
    static const FunFilter creative[] = {FunFilter::OldFilm, FunFilter::Comic,  FunFilter::Sketch,
                                         FunFilter::Neon,    FunFilter::Pixel,  FunFilter::Halftone,
                                         FunFilter::Thermal, FunFilter::NightVision, FunFilter::Glitch,
                                         FunFilter::Negative};
    static const FunFilter silly[] = {FunFilter::BigHead, FunFilter::TinyHead,   FunFilter::Swirl,
                                      FunFilter::Funhouse, FunFilter::MirrorTwin, FunFilter::Squish};
    if (!m_looks->contains(filterId(FunFilter::None))) {
        for (FunFilter f : looks)
            m_looks->addTile(filterId(f), app::fun::filterName(f),
                             f == FunFilter::None ? noneThumbnail() : filterThumbnail(f));
        for (FunFilter f : creative)
            m_creative->addTile(filterId(f), app::fun::filterName(f), filterThumbnail(f));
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
    m_myLooks->addTile(QLatin1String(kAddTile), tr("Import…"), addThumbnail(), false,
                       tr("Import a color look from a .cube (LUT) file — thousands are free online"));
}

void FunPanel::rebuildSeasonal()
{
    m_seasonal->clear();
    m_seasonal->addTile(QString(), tr("None"), noneThumbnail());
    const QString today = app::fun::seasonForDate(QDate::currentDate());
    QString todayName = tr("nothing in summer");
    for (const auto &item : app::fun::seasonalItems())
        if (item.id == today)
            todayName = item.name;
    m_seasonal->addTile(QStringLiteral("auto"), tr("Automatic"),
                        today.isEmpty() ? noneThumbnail() : seasonThumbnail(today), false,
                        tr("Picks a decoration by date — today: %1").arg(todayName));
    for (const auto &item : app::fun::seasonalItems())
        m_seasonal->addTile(item.id, item.name, seasonThumbnail(item.id));
}

void FunPanel::rebuildOverlays()
{
    m_overlays->clear();
    m_overlays->addTile(QString(), tr("None"), noneThumbnail());
    for (const auto &item : app::fun::builtinFrames())
        m_overlays->addTile(item.id, item.name, filterThumbnail(FunFilter::None, nullptr, item.id.toLatin1().constData()));
    for (const QString &path : app::fun::libraryFiles(app::fun::Library::Overlays))
        m_overlays->addTile(path, QFileInfo(path).completeBaseName(), imageThumbnail(loadThumb(path), true), true,
                            QFileInfo(path).fileName());
    m_overlays->addTile(QLatin1String(kAddTile), tr("Your Own…"), addThumbnail(), false,
                        tr("A PNG with transparency (frames, borders, logos), ideally 16:9"));
}

void FunPanel::syncFromModel()
{
    m_syncing = true;
    const cam::EffectParams &e = m_controller.effects();
    if (m_strength) {
        const QString current = e.filter == FunFilter::CustomLook ? lookId(QString::fromStdString(e.lookPath))
                                                                  : filterId(e.filter);
        TileGrid *grids[] = {m_looks, m_creative, m_silly, m_myLooks};
        for (TileGrid *g : grids)
            g->setCurrent(g->contains(current) ? current : QString());
        // Show the category of a filter chosen elsewhere (a preset, say).
        if (e.filter != FunFilter::None && !grids[m_category->currentIndex()]->contains(current))
            for (int i = 0; i < 4; ++i)
                if (grids[i]->contains(current))
                    showCategory(i);
        m_strength->setValue(e.filterStrength);
        m_strength->setEnabled(e.filter != FunFilter::None && e.filter != FunFilter::MirrorTwin);
        m_strength->setLabel(e.filter == FunFilter::Pixel ? tr("Pixel size") : tr("Strength"));
    }
    if (m_seasonal) {
        m_overlays->setCurrent(QString::fromStdString(e.overlayPath));
        m_seasonal->setCurrent(QString::fromStdString(e.seasonal));
        m_greeting->setChecked(e.seasonalText);
        m_greetingRow->setVisible(e.seasonal == "confetti" ||
                                  (e.seasonal == "auto" &&
                                   app::fun::seasonForDate(QDate::currentDate()) == QLatin1String("confetti")));
        m_nameTag->setChecked(e.nameTag);
        if (m_tagName->text().toStdString() != e.nameTagName)
            m_tagName->setText(QString::fromStdString(e.nameTagName));
        if (m_tagTitle->text().toStdString() != e.nameTagTitle)
            m_tagTitle->setText(QString::fromStdString(e.nameTagTitle));
        m_badge->setCurrentIndex(std::max(0, m_badge->findData(e.badge)));
    }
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
    showCategory(3);
    cam::EffectParams e = m_controller.effects();
    e.filter = FunFilter::CustomLook;
    e.lookPath = stored.toStdString();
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
