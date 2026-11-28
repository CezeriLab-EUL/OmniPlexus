//
// Created by dunamis on 25/02/2026.
//

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#ifndef OPX_TARGET_EMBEDDED

#include "opx/pc/transport/serial/PcSerialTransport.h"

#include <algorithm>
#include <boost/asio.hpp>

#ifndef _WIN32
#include <sys/ioctl.h>
#endif

// Backstop: NOMINMAX is set in CMake, but if windows.h was pulled in without
// it, these macros would break std::min / std::max below.
#ifdef _WIN32
#undef min
#undef max
#endif

struct PcSerialTransport::Impl {
  boost::asio::io_context io;
  boost::asio::serial_port port{io};
};

PcSerialTransport::PcSerialTransport(const std::string &portName,
                                     uint32_t baudRate)
    : impl(std::make_unique<Impl>()) {
  impl->port.open(portName);
  impl->port.set_option(boost::asio::serial_port_base::baud_rate(baudRate));
  impl->port.set_option(boost::asio::serial_port_base::character_size(8));
  impl->port.set_option(boost::asio::serial_port_base::stop_bits(
      boost::asio::serial_port_base::stop_bits::one));
  impl->port.set_option(boost::asio::serial_port_base::parity(
      boost::asio::serial_port_base::parity::none));
  impl->port.set_option(boost::asio::serial_port_base::flow_control(
      boost::asio::serial_port_base::flow_control::none));
}

PcSerialTransport::~PcSerialTransport() {
  if (impl->port.is_open()) {
    impl->port.close();
  }
}

bool PcSerialTransport::send(const SerializedData &data) {
  boost::system::error_code ec;
  const size_t bytesWritten = boost::asio::write(
      impl->port, boost::asio::buffer(data.data, data.size), ec);

  if (ec) {
    return false;
  }

  return bytesWritten == data.size;
}

uint16_t PcSerialTransport::bytesAvailable() {
  if (stagingHead < stagingTail) {
    return stagingTail - stagingHead;
  }

  stagingHead = 0;
  stagingTail = 0;

  boost::asio::serial_port::native_handle_type handle =
      impl->port.native_handle();
  int bytesReady = 0;

#ifdef _WIN32
  COMSTAT comStat;
  DWORD errors;
  if (ClearCommError(handle, &errors, &comStat)) {
    bytesReady = static_cast<int>(comStat.cbInQue);
  }
#else
  if (ioctl(handle, FIONREAD, &bytesReady) < 0) {
    bytesReady = 0;
  }
#endif
  if (bytesReady <= 0)
    return 0;

  const size_t toRead =
      std::min(static_cast<size_t>(bytesReady), sizeof(stagingBuffer));

  boost::system::error_code ec;
  const size_t bytesRead =
      impl->port.read_some(boost::asio::buffer(stagingBuffer, toRead), ec);

  if (ec || bytesRead == 0)
    return 0;

  stagingTail = static_cast<uint16_t>(bytesRead);
  return stagingTail;
}

#endif
