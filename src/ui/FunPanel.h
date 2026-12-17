// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QStackedWidget;
class QVBoxLayout;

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
    // The Filters page (picture filters) or the Decorate page (seasonal,
    // frame, name tag and badge).
    enum class Page { Filters, Decorate };
    FunPanel(app::CameraController &controller, Page page, QWidget *parent = nullptr);

    void syncFromModel();

private:
    void buildFiltersPage(QVBoxLayout *v);
    void buildDecoratePage(QVBoxLayout *v);
    void showCategory(int index);
    void rebuildFilters();
    void rebuildOverlays();
    void rebuildSeasonal();
    void importLook();
    void addOverlay();

    app::CameraController &m_controller;
    bool m_syncing = false;

    // Filters page (null on the Decorate page)
    QComboBox *m_category = nullptr;
    QStackedWidget *m_grids = nullptr;
    TileGrid *m_looks = nullptr;
    TileGrid *m_creative = nullptr;
    TileGrid *m_silly = nullptr;
    TileGrid *m_myLooks = nullptr;
    SliderRow *m_strength = nullptr;
    // Decorate page (null on the Filters page)
    TileGrid *m_overlays = nullptr;
    TileGrid *m_seasonal = nullptr;
    QCheckBox *m_greeting = nullptr;
    QWidget *m_greetingRow = nullptr;
    QCheckBox *m_nameTag = nullptr;
    QLineEdit *m_tagName = nullptr;
    QLineEdit *m_tagTitle = nullptr;
    QComboBox *m_badge = nullptr;
};

} // namespace ui
