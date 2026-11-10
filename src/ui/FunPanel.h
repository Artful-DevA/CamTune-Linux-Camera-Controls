// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QWidget>

namespace app {
class CameraController;
}

namespace ui {

class SliderRow;
class TileGrid;

// Inspector page with fun filters, head stickers, custom looks and overlays.
class FunPanel : public QWidget {
    Q_OBJECT
public:
    explicit FunPanel(app::CameraController &controller, QWidget *parent = nullptr);

    void syncFromModel();

private:
    void rebuildFilters();
    void rebuildStickers();
    void rebuildOverlays();
    void importLook();
    void addSticker();
    void addOverlay();

    app::CameraController &m_controller;
    bool m_syncing = false;

    TileGrid *m_looks;
    TileGrid *m_silly;
    TileGrid *m_myLooks;
    SliderRow *m_strength;
    TileGrid *m_stickers;
    SliderRow *m_stickerSize;
    TileGrid *m_overlays;
};

} // namespace ui
