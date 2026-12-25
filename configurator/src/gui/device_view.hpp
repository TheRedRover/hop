#ifndef HOP_CONFIGURATOR_SRC_GUI_DEVICE_VIEW_HPP
#define HOP_CONFIGURATOR_SRC_GUI_DEVICE_VIEW_HPP

#include <QTableView>

namespace hop::configurator::gui {

/** A table view that says how to fill it while it has no rows. */
class DeviceView final : public QTableView {
    Q_OBJECT

  public:
    using QTableView::QTableView;

  protected:
    void paintEvent(QPaintEvent* event) override;
};

} // namespace hop::configurator::gui

#endif // HOP_CONFIGURATOR_SRC_GUI_DEVICE_VIEW_HPP
