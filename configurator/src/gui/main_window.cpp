#include "gui/main_window.hpp"
#include "gui/device_table_model.hpp"
#include "gui/row_delegates.hpp"
#include "inventory_csv.hpp"
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTableView>
#include <QToolBar>
#include <QVBoxLayout>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace hop::configurator::gui {
namespace {

// How long a refused edit stays in the status bar.
constexpr int MESSAGE_TIMEOUT_MS = 5000;

} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("HOP Configurator"));

    m_model = new DeviceTableModel(this);
    m_view  = new QTableView(this);
    m_view->setModel(m_model);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed |
                            QAbstractItemView::SelectedClicked);
    m_view->verticalHeader()->hide();
    m_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_view->horizontalHeader()->setSectionResizeMode(DeviceTableModel::RemoveColumn,
                                                     QHeaderView::ResizeToContents);

    m_view->setItemDelegateForColumn(DeviceTableModel::KeyColumn, new KeyDelegate(m_view));
    auto* remove = new ButtonDelegate(m_view);
    m_view->setItemDelegateForColumn(DeviceTableModel::RemoveColumn, remove);
    connect(remove, &ButtonDelegate::clicked, m_model, &DeviceTableModel::remove_row);

    auto* add = new QPushButton(QStringLiteral("+"), this);
    add->setToolTip(QStringLiteral("Add a device by hand"));
    add->setFixedWidth(add->sizeHint().height());
    connect(add, &QPushButton::clicked, this, &MainWindow::add_row);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addStretch();

    auto* central = new QWidget(this);
    auto* layout  = new QVBoxLayout(central);
    layout->addWidget(m_view);
    layout->addLayout(buttons);
    setCentralWidget(central);

    QToolBar* tools = addToolBar(QStringLiteral("Inventory"));
    tools->setMovable(false);
    tools->addAction(QStringLiteral("Open inventory…"), this, &MainWindow::open_inventory);

    m_scan_status = new QLabel(this);
    statusBar()->addPermanentWidget(m_scan_status);
    connect(m_model, &DeviceTableModel::refused, this, [this](const QString& reason) {
        statusBar()->showMessage(reason, MESSAGE_TIMEOUT_MS);
    });

    resize(720, 420);
    start_scanner();
}

MainWindow::~MainWindow() {
    // Its thread may still post a report, which Qt drops once the window is gone.
    m_scanner.reset();
}

void MainWindow::start_scanner() {
    // The handlers run on the scanner's thread. A queued connection runs the slots on this
    // window's thread, where the table lives.
    connect(
        this, &MainWindow::device_found, this,
        [this](const QString& device_id) { m_model->add_found(device_id.toStdString()); },
        Qt::QueuedConnection);
    connect(this, &MainWindow::scan_failed, this, &MainWindow::show_scan_failure,
            Qt::QueuedConnection);

    ScanHandlers handlers{
        .on_found =
            [this](const std::string& device_id) {
                emit device_found(QString::fromStdString(device_id));
            },
        .on_failure = [this](int error) { emit scan_failed(error); },
    };

    int error = 0;
    m_scanner = BluezScanner::start(std::move(handlers), error);
    if (!m_scanner) {
        m_scan_status->setText(QStringLiteral("Bluetooth unavailable: %1")
                                   .arg(QString::fromLocal8Bit(strerror(-error))));
        return;
    }

    m_scan_status->setText(QStringLiteral("Scanning for devices…"));
}

void MainWindow::show_scan_failure(int error) {
    m_scan_status->setText(
        QStringLiteral("Bluetooth stopped: %1").arg(QString::fromLocal8Bit(strerror(-error))));
}

void MainWindow::open_inventory() {
    const QString path =
        QFileDialog::getOpenFileName(this, QStringLiteral("Open inventory"), {},
                                     QStringLiteral("CSV files (*.csv);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("Open inventory"), file.errorString());
        return;
    }

    QByteArray text = file.readAll();
    std::optional<std::vector<InventoryEntry>> entries =
        read_inventory_csv(std::string_view(text.constData(), text.size()));

    // The file holds keys, which the entries keep from here.
    text.fill('\0');

    if (!entries.has_value()) {
        QMessageBox::warning(
            this, QStringLiteral("Open inventory"),
            QStringLiteral("An inventory starts with the line %1.")
                .arg(QString::fromLatin1(INVENTORY_HEADER.data(),
                                         static_cast<int>(INVENTORY_HEADER.size()))));
        return;
    }

    m_model->load_inventory(std::move(*entries));
}

void MainWindow::add_row() {
    const QModelIndex index = m_model->add_row();
    m_view->scrollTo(index);
    m_view->edit(index);
}

} // namespace hop::configurator::gui
