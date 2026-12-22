#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_KERNEL_ABI_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_KERNEL_ABI_HPP

#include "hop/transport/ble/address.hpp"
#include <algorithm>
#include <cstdint>
#include <sys/socket.h>

/**
 * The part of the Linux Bluetooth socket ABI that HOP uses, as the kernel defines it in
 * include/net/bluetooth/bluetooth.h and l2cap.h. libbluetooth-dev ships the same definitions,
 * but HOP needs only these few. Names follow the kernel. glibc already defines AF_BLUETOOTH and
 * SOL_BLUETOOTH in <sys/socket.h>.
 */
namespace hop::transport::ble::kernel {

/** The L2CAP protocol of an AF_BLUETOOTH socket. */
inline constexpr int BTPROTO_L2CAP = 0;

/** Socket option with a bt_security value. */
inline constexpr int BT_SECURITY = 4;
/** Request a channel that does not require Bluetooth pairing. */
inline constexpr std::uint8_t BT_SECURITY_LOW = 1;
/** Socket option with the outgoing MTU, the largest packet the peer accepts. */
inline constexpr int BT_SNDMTU = 12;
/** Socket option with the incoming MTU, the largest packet a read can return. */
inline constexpr int BT_RCVMTU = 13;

/** A public LE address, as opposed to a random one. */
inline constexpr std::uint8_t BDADDR_LE_PUBLIC = 0x01;

/** The value of the BT_SECURITY socket option. */
struct bt_security {
    std::uint8_t level;    ///< Such as BT_SECURITY_LOW.
    std::uint8_t key_size; ///< 0 for any.
};

/** A Bluetooth device address in the kernel's order. */
struct __attribute__((packed)) bdaddr_t {
    std::uint8_t b[6]; ///< Least significant first.
};

/** An L2CAP socket address. */
struct sockaddr_l2 {
    sa_family_t l2_family;       ///< AF_BLUETOOTH.
    std::uint16_t l2_psm;        ///< Little-endian.
    bdaddr_t l2_bdaddr;          ///< Device address.
    std::uint16_t l2_cid;        ///< 0 for a PSM.
    std::uint8_t l2_bdaddr_type; ///< Such as BDADDR_LE_PUBLIC.
};

// A different layout would make the kernel read the wrong fields.
static_assert(sizeof(bdaddr_t) == 6);
static_assert(sizeof(sockaddr_l2) == 14);

/** Convert an address to the kernel's byte order. */
inline bdaddr_t to_kernel(const Address& address) {
    bdaddr_t result{};
    std::ranges::reverse_copy(address.bytes, result.b);
    return result;
}

/** Convert a kernel address to the order in which it is written. */
inline Address from_kernel(const bdaddr_t& address) {
    Address result{};
    std::ranges::reverse_copy(address.b, result.bytes.begin());
    return result;
}

} // namespace hop::transport::ble::kernel

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_KERNEL_ABI_HPP
