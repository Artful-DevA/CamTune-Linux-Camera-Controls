// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QWidget>

namespace app {
class CameraController;
}

namespace ui {

class SliderRow;
class TileGrid;

// Inspector "Filters" page: picture filters, distortions, custom looks and overlays.
class FunPanel : public QWidget {
    Q_OBJECT
public:
    explicit FunPanel(app::CameraController &controller, QWidget *parent = nullptr);

    void syncFromModel();

private:
    void rebuildFilters();
    void rebuildOverlays();
    void importLook();
    void addOverlay();

    app::CameraController &m_controller;
    bool m_syncing = false;

    TileGrid *m_looks;
    TileGrid *m_creative;
    TileGrid *m_silly;
    TileGrid *m_myLooks;
    SliderRow *m_strength;
    TileGrid *m_overlays;
};

} // namespace ui
