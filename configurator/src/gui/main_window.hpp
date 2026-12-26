#ifndef HOP_CONFIGURATOR_SRC_GUI_MAIN_WINDOW_HPP
#define HOP_CONFIGURATOR_SRC_GUI_MAIN_WINDOW_HPP

#include "bluez_channel_opener.hpp"
#include "bluez_scanner.hpp"
#include "hop/configurator/attempt.hpp"
#include "hop/configurator/queue.hpp"
#include "hop/wifi/credentials.hpp"
#include <QMainWindow>
#include <QRgb>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;
class QTimer;
class QVBoxLayout;

namespace hop::configurator::gui {

class DeviceTableModel;

/**
 * The configurator's window: the device table, the Wi-Fi network and an overview beside it, the
 * inventory import, the scan and the attempts.
 */
class MainWindow final : public QMainWindow {
    Q_OBJECT

  public:
    /** Build the window and start scanning for devices. */
    explicit MainWindow(QWidget* parent = nullptr);

    /** Stop the attempts and the scan before the window goes away. */
    ~MainWindow() override;

    MainWindow(const MainWindow&)            = delete;
    MainWindow& operator=(const MainWindow&) = delete;

  signals:
    /** The devices in range changed. Emitted on the scanner's thread. */
    void devices_nearby(const std::vector<std::string>& device_ids);

    /** The scanner stopped after a failure. Emitted on the scanner's thread. */
    void scan_failed(int error);

    /** A queued attempt reached a stage. Emitted on a worker's thread. */
    void attempt_stage_reached(std::size_t attempt, hop::configurator::AttemptStage stage);

    /** A queued attempt ended. Emitted on a worker's thread or in cancel_all(). */
    void attempt_ended(std::size_t attempt, const hop::configurator::AttemptOutcome& outcome);

  private:
    /** Build the bar at the top: the name of the tool and the inventory import. */
    QWidget* create_header();

    /** Build the device table with its title and the button that adds a row. */
    QWidget* create_devices();

    /** Build the panel beside the table: the Wi-Fi network, the overview and the buttons. */
    QWidget* create_sidebar();

    /** Build the bar at the bottom: the scan and what the attempts are doing. */
    QWidget* create_footer();

    /** Add a line to the overview and return the label that shows its count. */
    QLabel* add_overview_line(QVBoxLayout* layout, const QString& caption, QRgb dot);

    /** Start the scanner, whose handlers hand their reports to this window's thread. */
    void start_scanner();

    /** Start the queue, whose handlers hand their reports to this window's thread. */
    void start_queue();

    /** Show the state of the scan, with a dot of the given colour. */
    void show_scan_status(const QString& text, QRgb dot, QRgb halo);

    /** Show the counts, and enable the controls that make sense now. */
    void show_overview();

    /** Show a message at the bottom for a few seconds. */
    void show_message(const QString& text);

    /** Say what is missing from the Wi-Fi settings, or nothing once they are valid. */
    void check_wifi();

    /** Ask for an inventory file and load it into the table. */
    void open_inventory();

    /** Add an empty row and start editing its ID. */
    void add_row();

    /** Start the attempt of one row with the Wi-Fi settings beside the table. */
    void start_row(int row);

    /** Start the attempt of every row whose button works. */
    void start_all();

    /** Ask the device of one row what it is doing. */
    void check_row(int row);

    /** Ask every device whose check button works what it is doing. */
    void check_all();

    /** Return the Wi-Fi settings beside the table, or nullopt if they are not valid. */
    [[nodiscard]]
    std::optional<hop::wifi::WifiCredentials> wifi_credentials() const;

    /** Push the attempt of one row, or its status check if there are no Wi-Fi settings. Return
     * false if the row cannot do that now. */
    bool push(int row, const std::optional<hop::wifi::WifiCredentials>& wifi);

    // Widgets, owned by the window as Qt children are.
    DeviceTableModel* m_model = nullptr;
    QTableView* m_view        = nullptr;
    QLabel* m_file_name       = nullptr;
    QLabel* m_count           = nullptr;
    QLineEdit* m_ssid         = nullptr;
    QLineEdit* m_passphrase   = nullptr;
    QComboBox* m_security     = nullptr;
    QLabel* m_wifi_problem    = nullptr;
    QLabel* m_found           = nullptr;
    QLabel* m_ready           = nullptr;
    QLabel* m_configured      = nullptr;
    QLabel* m_failed          = nullptr;
    QPushButton* m_start_all  = nullptr;
    QPushButton* m_cancel_all = nullptr;
    QPushButton* m_check_all  = nullptr;
    QLabel* m_scan_dot        = nullptr;
    QLabel* m_scan_status     = nullptr;
    QLabel* m_activity        = nullptr;
    QTimer* m_message_timer   = nullptr;

    // In the order they depend on each other. The destructor stops them in reverse.
    std::unique_ptr<BluezScanner> m_scanner;
    std::unique_ptr<BluezChannelOpener> m_opener;
    std::unique_ptr<AttemptQueue> m_queue;
};

} // namespace hop::configurator::gui

#endif // HOP_CONFIGURATOR_SRC_GUI_MAIN_WINDOW_HPP
