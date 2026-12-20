#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_KERNEL_ABI_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_KERNEL_ABI_HPP

#include "hop/transport/ble/address.hpp"
#include <cstddef>
#include <cstdint>
#include <sys/socket.h>

/**
 * The part of the Linux Bluetooth socket ABI that HOP uses, as defined in the kernel's
 * include/net/bluetooth/bluetooth.h and l2cap.h. libbluetooth-dev ships the same definitions,
 * but HOP needs only these few. Names follow the kernel. glibc already defines AF_BLUETOOTH
 * and SOL_BLUETOOTH in <sys/socket.h>.
 */
namespace hop::transport::ble::kernel {

inline constexpr int BTPROTO_L2CAP = 0;

/** Socket option with a bt_security value. */
inline constexpr int BT_SECURITY = 4;
/** No encryption or authentication on the link, so the kernel never starts pairing. */
inline constexpr std::uint8_t BT_SECURITY_LOW = 1;
/** Socket option with the outgoing MTU, the largest packet the peer accepts. */
inline constexpr int BT_SNDMTU = 12;
/** Socket option with the incoming MTU, the largest packet a read can return. */
inline constexpr int BT_RCVMTU = 13;

inline constexpr std::uint8_t BDADDR_LE_PUBLIC = 0x01;

struct bt_security {
    std::uint8_t level;
    std::uint8_t key_size;
};

/** Bluetooth device address, least significant byte first. */
struct __attribute__((packed)) bdaddr_t {
    std::uint8_t b[6];
};

struct sockaddr_l2 {
    sa_family_t l2_family;
    /** Little-endian. */
    std::uint16_t l2_psm;
    bdaddr_t l2_bdaddr;
    std::uint16_t l2_cid;
    std::uint8_t l2_bdaddr_type;
};

/** Convert an address to the kernel's byte order. */
inline bdaddr_t to_kernel(const Address& address) {
    bdaddr_t result{};
    for (std::size_t i = 0; i < address.bytes.size(); ++i) {
        result.b[i] = address.bytes[address.bytes.size() - 1 - i];
    }

    return result;
}

/** Convert a kernel address to the order in which it is written. */
inline Address from_kernel(const bdaddr_t& address) {
    Address result{};
    for (std::size_t i = 0; i < result.bytes.size(); ++i) {
        result.bytes[i] = address.b[result.bytes.size() - 1 - i];
    }

    return result;
}

} // namespace hop::transport::ble::kernel

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_KERNEL_ABI_HPP
