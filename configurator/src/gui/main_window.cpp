#include "gui/main_window.hpp"
#include "gui/device_table_model.hpp"
#include "gui/device_view.hpp"
#include "gui/icons.hpp"
#include "gui/row_delegates.hpp"
#include "gui/theme.hpp"
#include "hop/configurator/channel_opener.hpp"
#include "inventory_csv.hpp"
#include <QAction>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <chrono>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace hop::configurator::gui {
namespace {

// How long a message stays at the bottom.
constexpr int MESSAGE_TIMEOUT_MS = 5000;

// How often the spinners of running rows move.
constexpr int ANIMATION_INTERVAL_MS = 100;

// The height of a table row, roomy enough for the icons and buttons.
constexpr int ROW_HEIGHT = 48;

// The width of the panel beside the table.
constexpr int SIDEBAR_WIDTH = 280;

// One attempt at a time, so a person can follow each device in the table.
constexpr std::size_t PARALLEL_ATTEMPTS = 1;

// The longest wait for the TLS handshake on each link.
constexpr std::chrono::seconds HANDSHAKE_TIMEOUT{10};

/** Return a label with an object name, which the style sheet styles. */
QLabel* styled_label(const QString& text, const QString& name, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(name);
    return label;
}

/** Draw a dot, with a pale ring around it if the ring's colour differs from the background. */
QPixmap dot_pixmap(QRgb dot, QRgb halo, int dot_size, int ring) {
    const int size    = dot_size + 2 * ring;
    const qreal ratio = qApp->devicePixelRatio();
    QPixmap pixmap(QSize(size, size) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(halo));
    painter.drawEllipse(QRectF(0, 0, size, size));
    painter.setBrush(QColor(dot));
    painter.drawEllipse(QRectF(ring, ring, dot_size, dot_size));
    return pixmap;
}

/** Draw the tool's mark: a white line icon on a rounded accent square. */
QPixmap logo_pixmap() {
    constexpr int SIZE = 29;
    const qreal ratio  = qApp->devicePixelRatio();
    QPixmap pixmap(QSize(SIZE, SIZE) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(theme::ACCENT));
    painter.drawRoundedRect(QRectF(0, 0, SIZE, SIZE), 7, 7);
    painter.drawPixmap(QRect(5, 5, 19, 19), icon_pixmap(QStringLiteral("logo"), 0xFFFFFF, 19));
    return pixmap;
}

/** Return a label that shows an icon in one colour. */
QLabel* icon_label(const QString& name, QRgb colour, int size, QWidget* parent) {
    auto* label = new QLabel(parent);
    label->setPixmap(icon_pixmap(name, colour, size));
    return label;
}

} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("HOP Configurator"));

    m_message_timer = new QTimer(this);
    m_message_timer->setSingleShot(true);
    connect(m_message_timer, &QTimer::timeout, this, &MainWindow::show_overview);

    auto* workspace = new QHBoxLayout;
    workspace->setContentsMargins(0, 0, 0, 0);
    workspace->setSpacing(0);
    workspace->addWidget(create_devices(), 1);
    workspace->addWidget(create_sidebar());

    auto* central = new QWidget(this);
    central->setObjectName(QStringLiteral("central"));
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(create_header());
    layout->addLayout(workspace, 1);
    layout->addWidget(create_footer());
    setCentralWidget(central);

    connect(m_model, &DeviceTableModel::refused, this, &MainWindow::show_message);

    // The overview follows every change except a spinner's frame.
    connect(m_model, &QAbstractItemModel::modelReset, this, &MainWindow::show_overview);
    connect(m_model, &QAbstractItemModel::rowsInserted, this, &MainWindow::show_overview);
    connect(m_model, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
                if (roles != QList<int>{DeviceTableModel::FRAME_ROLE}) {
                    show_overview();
                }
            });

    auto* animation = new QTimer(this);
    connect(animation, &QTimer::timeout, m_model, &DeviceTableModel::advance_animation);
    animation->start(ANIMATION_INTERVAL_MS);

    resize(1040, 660);
    start_scanner();
    start_queue();
    check_wifi();
    show_overview();
}

MainWindow::~MainWindow() {
    // Their threads may still post a report, which Qt drops once the window is gone. The queue
    // opens links through the opener, which reads addresses from the scanner.
    m_queue.reset();
    m_opener.reset();
    m_scanner.reset();
}

QWidget* MainWindow::create_header() {
    auto* logo = new QLabel(this);
    logo->setPixmap(logo_pixmap());

    m_file_name = styled_label({}, QStringLiteral("hint"), this);
    auto* open  = new QPushButton(line_icon(QStringLiteral("folder"), theme::SOFT_TEXT),
                                  QStringLiteral("Open inventory…"), this);
    connect(open, &QPushButton::clicked, this, &MainWindow::open_inventory);

    auto* header = new QFrame(this);
    header->setObjectName(QStringLiteral("header"));
    auto* layout = new QHBoxLayout(header);
    layout->setContentsMargins(23, 14, 23, 14);
    layout->setSpacing(10);
    layout->addWidget(logo);
    layout->addWidget(
        styled_label(QStringLiteral("HOP Configurator"), QStringLiteral("title"), this));
    layout->addStretch();
    layout->addWidget(m_file_name);
    layout->addSpacing(4);
    layout->addWidget(open);
    return header;
}

QWidget* MainWindow::create_devices() {
    m_model = new DeviceTableModel(this);
    m_view  = new DeviceView(this);
    m_view->setModel(m_model);
    m_view->setShowGrid(false);
    m_view->setMouseTracking(true);
    m_view->setFocusPolicy(Qt::NoFocus);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed |
                            QAbstractItemView::SelectedClicked);
    m_view->setIconSize(QSize(15, 15));
    m_view->verticalHeader()->hide();
    m_view->verticalHeader()->setDefaultSectionSize(ROW_HEIGHT);

    QHeaderView* columns = m_view->horizontalHeader();
    columns->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    columns->setHighlightSections(false);
    columns->setSectionResizeMode(QHeaderView::Stretch);

    m_view->setItemDelegateForColumn(DeviceTableModel::IdColumn, new DeviceIdDelegate(m_view));
    m_view->setItemDelegateForColumn(DeviceTableModel::KeyColumn, new KeyDelegate(m_view));
    m_view->setItemDelegateForColumn(DeviceTableModel::StatusColumn, new StatusDelegate(m_view));

    auto* action = new ButtonDelegate(ButtonDelegate::Look::Link, m_view);
    m_view->setItemDelegateForColumn(DeviceTableModel::ActionColumn, action);
    connect(action, &ButtonDelegate::clicked, this, &MainWindow::start_row);
    auto* check = new ButtonDelegate(ButtonDelegate::Look::Check, m_view);
    m_view->setItemDelegateForColumn(DeviceTableModel::CheckColumn, check);
    connect(check, &ButtonDelegate::clicked, this, &MainWindow::check_row);
    auto* remove = new ButtonDelegate(ButtonDelegate::Look::Trash, m_view);
    m_view->setItemDelegateForColumn(DeviceTableModel::RemoveColumn, remove);
    connect(remove, &ButtonDelegate::clicked, m_model, &DeviceTableModel::remove_row);

    // The button columns keep the width of their widest button, whatever the rows show now.
    const std::pair<int, ButtonDelegate*> button_columns[] = {
        {DeviceTableModel::ActionColumn, action},
        {DeviceTableModel::CheckColumn, check},
        {DeviceTableModel::RemoveColumn, remove},
    };
    for (const auto& [column, delegate] : button_columns) {
        columns->setSectionResizeMode(column, QHeaderView::Fixed);
        columns->resizeSection(
            column, delegate->column_width(m_view->font(), DeviceTableModel::action_texts()));
    }

    m_count   = styled_label({}, QStringLiteral("count"), this);
    auto* add = new QPushButton(line_icon(QStringLiteral("plus"), theme::LINK),
                                QStringLiteral("Add device"), this);
    add->setObjectName(QStringLiteral("flat"));
    add->setToolTip(QStringLiteral("Add a row and type the device's ID and key"));
    connect(add, &QPushButton::clicked, this, &MainWindow::add_row);

    auto* toolbar = new QHBoxLayout;
    toolbar->setContentsMargins(0, 18, 0, 14);
    toolbar->setSpacing(9);
    toolbar->addWidget(styled_label(QStringLiteral("Devices"), QStringLiteral("title"), this));
    toolbar->addWidget(m_count, 0, Qt::AlignVCenter);
    toolbar->addStretch();
    toolbar->addWidget(add);

    auto* devices = new QWidget(this);
    auto* layout  = new QVBoxLayout(devices);
    layout->setContentsMargins(21, 0, 21, 20);
    layout->setSpacing(0);
    layout->addLayout(toolbar);
    layout->addWidget(m_view, 1);
    return devices;
}

QWidget* MainWindow::create_sidebar() {
    m_ssid = new QLineEdit(this);
    m_ssid->setPlaceholderText(QStringLiteral("Network name"));
    connect(m_ssid, &QLineEdit::textChanged, this, &MainWindow::check_wifi);

    m_passphrase = new QLineEdit(this);
    m_passphrase->setEchoMode(QLineEdit::Password);
    connect(m_passphrase, &QLineEdit::textChanged, this, &MainWindow::check_wifi);

    // The eye shows the passphrase while it is pressed in, so a typo can be found.
    QAction* reveal = m_passphrase->addAction(line_icon(QStringLiteral("eye"), theme::ICON),
                                              QLineEdit::TrailingPosition);
    reveal->setCheckable(true);
    reveal->setToolTip(QStringLiteral("Show the passphrase"));
    connect(reveal, &QAction::toggled, this, [this, reveal](bool shown) {
        m_passphrase->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password);
        reveal->setIcon(
            line_icon(shown ? QStringLiteral("eye-off") : QStringLiteral("eye"), theme::ICON));
        reveal->setToolTip(shown ? QStringLiteral("Hide the passphrase")
                                 : QStringLiteral("Show the passphrase"));
    });

    // HOP joins the personal networks that NetworkManager calls WPA2/WPA3 and WPA3 only.
    m_security = new QComboBox(this);
    m_security->addItem(QStringLiteral("WPA2/WPA3"));
    m_security->addItem(QStringLiteral("WPA3 only"));
    connect(m_security, &QComboBox::currentIndexChanged, this, &MainWindow::check_wifi);

    m_wifi_problem = styled_label({}, QStringLiteral("hint"), this);
    m_wifi_problem->setWordWrap(true);

    auto* network_title = new QHBoxLayout;
    network_title->setSpacing(9);
    network_title->addWidget(icon_label(QStringLiteral("wifi"), theme::SOFT_TEXT, 18, this));
    network_title->addWidget(
        styled_label(QStringLiteral("Target network"), QStringLiteral("section_title"), this));
    network_title->addStretch();

    auto* rule = new QFrame(this);
    rule->setObjectName(QStringLiteral("rule"));
    rule->setFixedHeight(1);

    m_cancel_all = new QPushButton(line_icon(QStringLiteral("stop"), theme::SOFT_TEXT),
                                   QStringLiteral("Cancel all"), this);
    m_cancel_all->setToolTip(QStringLiteral("Stop the running attempt and the waiting ones"));
    connect(m_cancel_all, &QPushButton::clicked, this, [this] {
        if (m_queue) {
            m_queue->cancel_all();
        }
    });

    m_check_all = new QPushButton(line_icon(QStringLiteral("activity"), theme::SOFT_TEXT),
                                  QStringLiteral("Check all"), this);
    m_check_all->setToolTip(QStringLiteral("Ask every device in range what it is doing"));
    connect(m_check_all, &QPushButton::clicked, this, &MainWindow::check_all);

    m_start_all = new QPushButton(line_icon(QStringLiteral("play"), 0xFFFFFF),
                                  QStringLiteral("Start all"), this);
    m_start_all->setObjectName(QStringLiteral("primary"));
    m_start_all->setToolTip(QStringLiteral("Start every device whose Start or Retry button works"));
    connect(m_start_all, &QPushButton::clicked, this, &MainWindow::start_all);

    auto* sidebar = new QFrame(this);
    sidebar->setObjectName(QStringLiteral("sidebar"));
    sidebar->setFixedWidth(SIDEBAR_WIDTH);
    auto* layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(21, 23, 21, 20);
    layout->setSpacing(0);
    layout->addLayout(network_title);
    layout->addSpacing(18);
    layout->addWidget(
        styled_label(QStringLiteral("Network name (SSID)"), QStringLiteral("field_label"), this));
    layout->addSpacing(7);
    layout->addWidget(m_ssid);
    layout->addSpacing(16);
    layout->addWidget(
        styled_label(QStringLiteral("Passphrase"), QStringLiteral("field_label"), this));
    layout->addSpacing(7);
    layout->addWidget(m_passphrase);
    layout->addSpacing(16);
    layout->addWidget(
        styled_label(QStringLiteral("Security"), QStringLiteral("field_label"), this));
    layout->addSpacing(7);
    layout->addWidget(m_security);
    layout->addSpacing(10);
    layout->addWidget(m_wifi_problem);
    layout->addSpacing(14);
    layout->addWidget(rule);
    layout->addSpacing(20);
    layout->addWidget(
        styled_label(QStringLiteral("Overview"), QStringLiteral("section_title"), this));
    layout->addSpacing(16);
    m_found      = add_overview_line(layout, QStringLiteral("Found nearby"), theme::ICON);
    m_ready      = add_overview_line(layout, QStringLiteral("Ready"), theme::BUSY);
    m_configured = add_overview_line(layout, QStringLiteral("Configured"), theme::FOUND);
    m_failed     = add_overview_line(layout, QStringLiteral("Failed"), theme::DANGER);
    layout->addStretch();

    auto* secondary = new QHBoxLayout;
    secondary->setSpacing(8);
    secondary->addWidget(m_cancel_all);
    secondary->addWidget(m_check_all);
    layout->addLayout(secondary);
    layout->addSpacing(8);
    layout->addWidget(m_start_all);
    return sidebar;
}

QLabel* MainWindow::add_overview_line(QVBoxLayout* layout, const QString& caption, QRgb dot) {
    auto* mark = new QLabel(this);
    mark->setPixmap(dot_pixmap(dot, dot, 6, 0));
    auto* count = styled_label({}, QStringLiteral("overview_count"), this);

    auto* line = new QHBoxLayout;
    line->setSpacing(8);
    line->addWidget(mark);
    line->addWidget(styled_label(caption, QStringLiteral("overview_caption"), this));
    line->addStretch();
    line->addWidget(count);
    layout->addLayout(line);
    layout->addSpacing(13);
    return count;
}

QWidget* MainWindow::create_footer() {
    m_scan_dot    = new QLabel(this);
    m_scan_status = styled_label({}, QStringLiteral("footer_text"), this);
    m_activity    = styled_label({}, QStringLiteral("footer_text"), this);

    auto* footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("footer"));
    auto* layout = new QHBoxLayout(footer);
    layout->setContentsMargins(21, 7, 21, 7);
    layout->setSpacing(8);
    layout->addWidget(m_scan_dot);
    layout->addWidget(m_scan_status);
    layout->addStretch();
    layout->addWidget(m_activity);
    return footer;
}

void MainWindow::start_scanner() {
    // The handlers run on the scanner's thread. A queued connection runs the slots on this
    // window's thread, where the table lives.
    connect(this, &MainWindow::devices_nearby, m_model, &DeviceTableModel::set_nearby,
            Qt::QueuedConnection);
    connect(
        this, &MainWindow::scan_failed, this,
        [this](int error) {
            show_scan_status(QStringLiteral("Bluetooth stopped: %1")
                                 .arg(QString::fromLocal8Bit(strerror(-error))),
                             theme::DANGER, theme::DANGER_TINT);
        },
        Qt::QueuedConnection);

    ScanHandlers handlers{
        .on_nearby =
            [this](const std::vector<std::string>& device_ids) { emit devices_nearby(device_ids); },
        .on_failure = [this](int error) { emit scan_failed(error); },
    };

    int error = 0;
    m_scanner = BluezScanner::start(std::move(handlers), error);
    if (!m_scanner) {
        show_scan_status(QStringLiteral("Bluetooth unavailable: %1")
                             .arg(QString::fromLocal8Bit(strerror(-error))),
                         theme::DANGER, theme::DANGER_TINT);
        return;
    }

    show_scan_status(QStringLiteral("Scanning for devices…"), theme::FOUND, theme::FOUND_HALO);
}

void MainWindow::start_queue() {
    // Without a scanner no device is ever nearby, so no row could start.
    if (!m_scanner) {
        return;
    }

    // The handlers run on the workers' threads, and cancel_all() runs on this one. A queued
    // connection delivers both after the slot that pushed the attempt has recorded its number.
    connect(this, &MainWindow::attempt_stage_reached, m_model, &DeviceTableModel::attempt_stage,
            Qt::QueuedConnection);
    connect(this, &MainWindow::attempt_ended, m_model, &DeviceTableModel::attempt_finished,
            Qt::QueuedConnection);

    QueueHandlers handlers{
        .on_stage = [this](std::size_t attempt,
                           AttemptStage stage) { emit attempt_stage_reached(attempt, stage); },
        .on_outcome =
            [this](std::size_t attempt, const AttemptOutcome& outcome) {
                emit attempt_ended(attempt, outcome);
            },
    };

    m_opener = std::make_unique<BluezChannelOpener>(*m_scanner);
    m_queue  = std::make_unique<AttemptQueue>(PARALLEL_ATTEMPTS, std::move(handlers));
}

void MainWindow::show_scan_status(const QString& text, QRgb dot, QRgb halo) {
    m_scan_dot->setPixmap(dot_pixmap(dot, halo, 7, 3));
    m_scan_status->setText(text);
}

void MainWindow::show_overview() {
    const DeviceTableModel::Overview overview = m_model->overview();
    m_count->setText(QString::number(overview.rows));
    m_found->setText(QStringLiteral("%1 / %2").arg(overview.found).arg(overview.rows));
    m_ready->setText(QString::number(overview.ready));
    m_configured->setText(QString::number(overview.configured));
    m_failed->setText(QString::number(overview.failed));

    // The queue keeps its own copy of the settings, but changing them while devices join would
    // suggest that the running attempts follow.
    const bool running = overview.running > 0;
    m_ssid->setEnabled(!running);
    m_passphrase->setEnabled(!running);
    m_security->setEnabled(!running);
    m_start_all->setEnabled(m_model->any_action() && wifi_credentials().has_value());
    m_cancel_all->setEnabled(running);
    m_check_all->setEnabled(m_model->any_check());

    if (m_message_timer->isActive()) {
        return;
    }

    m_activity->setProperty("error", false);
    m_activity->setText(running ? QStringLiteral("%1 in progress…").arg(overview.running)
                                : QStringLiteral("%1 devices").arg(overview.rows));
    m_activity->style()->polish(m_activity);
}

void MainWindow::show_message(const QString& text) {
    m_activity->setProperty("error", true);
    m_activity->setText(text);
    m_activity->style()->polish(m_activity);
    m_message_timer->start(MESSAGE_TIMEOUT_MS);
}

void MainWindow::check_wifi() {
    const bool wpa3_only = m_security->currentIndex() == 1;
    m_passphrase->setPlaceholderText(wpa3_only ? QStringLiteral("1 to 128 characters")
                                               : QStringLiteral("8 to 63 characters"));

    QString problem;
    if (m_ssid->text().isEmpty()) {
        problem = QStringLiteral("Type the name of the network the devices join.");
    } else if (!hop::wifi::is_valid_ssid(m_ssid->text().toUtf8().toStdString())) {
        problem = QStringLiteral("A network name takes at most 32 bytes.");
    } else if (!wifi_credentials().has_value()) {
        problem = wpa3_only ? QStringLiteral("The passphrase takes 1 to 128 characters.")
                            : QStringLiteral("The passphrase takes 8 to 63 characters.");
    }

    m_wifi_problem->setText(problem);
    m_wifi_problem->setVisible(!problem.isEmpty());
    show_overview();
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
    m_file_name->setText(QFileInfo(path).fileName());
}

void MainWindow::add_row() {
    const QModelIndex index = m_model->add_row();
    m_view->scrollTo(index);
    m_view->edit(index);
}

void MainWindow::start_row(int row) {
    std::optional<hop::wifi::WifiCredentials> wifi = wifi_credentials();
    if (!wifi.has_value()) {
        show_message(QStringLiteral("Fill in the target network first."));
        m_ssid->setFocus();
        return;
    }

    push(row, wifi);
}

void MainWindow::start_all() {
    std::optional<hop::wifi::WifiCredentials> wifi = wifi_credentials();
    if (!wifi.has_value()) {
        return;
    }

    for (int row = 0; row < m_model->rowCount(); ++row) {
        if (m_model->can_start(row)) {
            push(row, wifi);
        }
    }
}

void MainWindow::check_row(int row) {
    push(row, std::nullopt);
}

void MainWindow::check_all() {
    for (int row = 0; row < m_model->rowCount(); ++row) {
        if (m_model->can_check(row)) {
            push(row, std::nullopt);
        }
    }
}

std::optional<hop::wifi::WifiCredentials> MainWindow::wifi_credentials() const {
    const auto security = m_security->currentIndex() == 1 ? hop::wifi::PersonalSecurity::Wpa3Only
                                                          : hop::wifi::PersonalSecurity::Wpa2Wpa3;

    QByteArray passphrase = m_passphrase->text().toUtf8();
    hop::wifi::WifiCredentials wifi(m_ssid->text().toUtf8().toStdString(),
                                    std::string_view(passphrase.constData(), passphrase.size()),
                                    security);

    // The credentials keep their own copy, which wipes itself.
    passphrase.fill('\0');

    if (!hop::wifi::is_valid_credentials(wifi)) {
        return std::nullopt;
    }

    return wifi;
}

bool MainWindow::push(int row, const std::optional<hop::wifi::WifiCredentials>& wifi) {
    const bool allowed = wifi.has_value() ? m_model->can_start(row) : m_model->can_check(row);
    if (!m_queue || !allowed) {
        return false;
    }

    std::optional<hop::security::TlsCredentials> credentials = m_model->credentials(row);
    if (!credentials.has_value()) {
        return false;
    }

    const std::string device_id = credentials->device_id;
    Connect connect = make_connect(*m_opener, std::move(*credentials), HANDSHAKE_TIMEOUT);
    if (wifi.has_value()) {
        m_model->attempt_queued(device_id, m_queue->push(std::move(connect), *wifi));
    } else {
        m_model->check_queued(device_id, m_queue->push_check(std::move(connect)));
    }

    return true;
}

} // namespace hop::configurator::gui
