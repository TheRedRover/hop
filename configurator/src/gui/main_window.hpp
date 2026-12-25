#ifndef HOP_CONFIGURATOR_SRC_GUI_MAIN_WINDOW_HPP
#define HOP_CONFIGURATOR_SRC_GUI_MAIN_WINDOW_HPP

#include "bluez_scanner.hpp"
#include <QMainWindow>
#include <memory>

class QLabel;
class QTableView;

namespace hop::configurator::gui {

class DeviceTableModel;

/** The configurator's window: the device table, the inventory import and the scan. */
class MainWindow final : public QMainWindow {
    Q_OBJECT

  public:
    /** Build the window and start scanning for devices. */
    explicit MainWindow(QWidget* parent = nullptr);

    /** Stop the scan before the window goes away. */
    ~MainWindow() override;

    MainWindow(const MainWindow&)            = delete;
    MainWindow& operator=(const MainWindow&) = delete;

  signals:
    /** The scanner found a device. Emitted on the scanner's thread. */
    void device_found(const QString& device_id);

    /** The scanner stopped after a failure. Emitted on the scanner's thread. */
    void scan_failed(int error);

  private:
    /** Start the scanner, whose handlers hand their reports to this window's thread. */
    void start_scanner();

    /** Show that the scan has stopped. */
    void show_scan_failure(int error);

    /** Ask for an inventory file and load it into the table. */
    void open_inventory();

    /** Add an empty row and start editing its ID. */
    void add_row();

    DeviceTableModel* m_model = nullptr; // Owned by the window, as Qt children are.
    QTableView* m_view        = nullptr;
    QLabel* m_scan_status     = nullptr;
    std::unique_ptr<BluezScanner> m_scanner;
};

} // namespace hop::configurator::gui

#endif // HOP_CONFIGURATOR_SRC_GUI_MAIN_WINDOW_HPP
