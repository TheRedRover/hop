#include "test_device.hpp"
#include "hop/systemd/handle.hpp"
#include "wifi/network_manager.hpp"
#include <cerrno>
#include <cstdint>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace hop::end_to_end {
namespace {

using namespace std::chrono_literals;

// The MTUs of an L2CAP channel that hopd typically gets.
constexpr hop::transport::ble::Mtu MTU{672, 672};

/** Leave the loop that runs the stop source. */
int on_stop(sd_event_source* source, int /*fd*/, std::uint32_t /*events*/, void* /*userdata*/) {
    return sd_event_exit(sd_event_source_get_event(source), 0);
}

} // namespace

TestDevice::~TestDevice() {
    stop();
}

bool TestDevice::start() {
    if (!network_manager.start()) {
        return false;
    }

    m_stop_fd = eventfd(0, EFD_CLOEXEC);
    if (m_stop_fd < 0 || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, m_links) < 0) {
        return false;
    }

    // The thread reports whether hopd's parts are ready, so no link can reach a half-built device.
    std::promise<int> ready;
    std::future<int> started = ready.get_future();
    m_thread = std::thread([this, ready = std::move(ready)]() mutable { run(ready); });
    return started.get() >= 0;
}

void TestDevice::stop() {
    if (m_thread.joinable()) {
        // Adding 1 to a fresh eventfd cannot fail, and the write wakes the loop to exit.
        const std::uint64_t wake = 1;
        [[maybe_unused]]
        const ssize_t written = write(m_stop_fd, &wake, sizeof wake);
        m_thread.join();
    }

    for (int& fd : m_links) {
        if (fd >= 0) {
            close(fd);
            fd = -1;
        }
    }

    if (m_stop_fd >= 0) {
        close(m_stop_fd);
        m_stop_fd = -1;
    }

    network_manager.stop();
}

void TestDevice::connect(int fd) {
    // A datagram of one int cannot be split, and the loop owns the fd from here.
    [[maybe_unused]]
    const ssize_t written = send(m_links[1], &fd, sizeof fd, 0);
}

bool TestDevice::wait_for_setup_complete(std::chrono::milliseconds timeout) {
    std::unique_lock lock(m_mutex);
    return m_completed.wait_for(lock, timeout, [this] { return m_setup_complete; });
}

void TestDevice::complete_setup() {
    {
        const std::lock_guard lock(m_mutex);
        m_setup_complete = true;
    }

    m_completed.notify_all();

    // hopd exits here, which closes the link, and the configurator waits for that.
    sd_event_exit(m_loop, 0);
}

void TestDevice::run(std::promise<int>& ready) {
    hop::systemd::EventLoop loop;
    hop::systemd::EventSource links;
    hop::systemd::EventSource stop_source;
    sd_bus* const bus = network_manager.bus();

    int result = sd_event_new(loop.reset_and_get_address());
    if (result >= 0) {
        result = sd_bus_attach_event(bus, loop.get(), 0);
    }

    // Short limits keep a failing test short. The lookup blocks, as it does in hopd.
    std::unique_ptr<hop::daemon::wifi::NetworkManager> wifi;
    if (result >= 0) {
        wifi = hop::daemon::wifi::NetworkManager::create(bus, loop.get(), {5s, 50ms}, result);
    }

    if (result >= 0) {
        result = sd_event_add_io(loop.get(), links.reset_and_get_address(), m_links[0], EPOLLIN,
                                 on_links, this);
    }

    if (result >= 0) {
        result = sd_event_add_io(loop.get(), stop_source.reset_and_get_address(), m_stop_fd,
                                 EPOLLIN, on_stop, nullptr);
    }

    if (result >= 0) {
        m_loop = loop.get();
        // The service is a private base, which only the class itself can hand out.
        hop::daemon::provisioning::Service& service = *this;
        m_controller =
            std::make_unique<hop::daemon::provisioning::Controller>(std::move(wifi), service);
    }

    ready.set_value(result);
    if (result >= 0) {
        sd_event_loop(loop.get());
    }

    // The connection uses the controller, and both use the loop.
    m_connection.reset();
    m_controller.reset();
    m_loop = nullptr;
    sd_bus_detach_event(bus);
}

int TestDevice::on_links(sd_event_source* /*source*/, int fd, std::uint32_t /*events*/,
                         void* userdata) {
    auto* device = static_cast<TestDevice*>(userdata);

    int link = -1;
    if (recv(fd, &link, sizeof link, 0) != sizeof link) {
        return 0;
    }

    // Replacing a connection closes it. hopd's listener turns a second link away instead, but
    // here the previous link is always lost already, and its hang-up may still wait in the loop.
    int error            = 0;
    device->m_connection = hop::daemon::ble::Connection::create(
        device->m_loop, link, MTU, device->m_credentials, *device->m_controller, error);
    return 0;
}

} // namespace hop::end_to_end
