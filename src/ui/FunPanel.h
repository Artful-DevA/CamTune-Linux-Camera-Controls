// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLineEdit;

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
    void rebuildSeasonal();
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
    TileGrid *m_seasonal;
    QCheckBox *m_greeting;
    QCheckBox *m_nameTag;
    QLineEdit *m_tagName;
    QLineEdit *m_tagTitle;
    QComboBox *m_badge;
};

} // namespace ui
