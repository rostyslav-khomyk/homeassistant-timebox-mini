#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include <BluetoothSerial.h>

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/socket/socket.h"
#include "esphome/core/component.h"

namespace esphome::timebox_proxy {

class TimeboxProxy : public Component {
 public:
  void set_address(uint64_t address);
  void set_rfcomm_channel(uint8_t channel) { this->rfcomm_channel_ = channel; }
  void set_tcp_port(uint16_t port) { this->tcp_port_ = port; }
  void set_auto_reconnect(bool auto_reconnect) { this->auto_reconnect_ = auto_reconnect; }
  void set_connected_sensor(binary_sensor::BinarySensor *sensor) { this->connected_sensor_ = sensor; }

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

 protected:
  static void connect_task_(void *parameter);
  void request_connect_();
  void perform_connect_();
  void disconnect_();

  bool setup_server_();
  void accept_client_();
  void read_client_();
  void close_client_();
  void parse_tcp_bytes_(const uint8_t *data, size_t size);
  void handle_tcp_packet_();
  void send_to_tcp_(const uint8_t *data, size_t size);
  void forward_bluetooth_input_();
  void publish_connection_state_();

  BluetoothSerial bluetooth_;
  uint8_t address_[6]{};
  uint8_t rfcomm_channel_{4};
  uint16_t tcp_port_{7777};
  bool auto_reconnect_{true};
  binary_sensor::BinarySensor *connected_sensor_{nullptr};

  std::unique_ptr<socket::ListenSocket> server_;
  std::unique_ptr<socket::Socket> client_;
  std::vector<uint8_t> tcp_packet_;
  size_t tcp_expected_length_{0};

  std::atomic<bool> connected_{false};
  std::atomic<bool> connecting_{false};
  bool last_published_connected_{false};
  bool has_published_connection_{false};
  uint32_t last_connection_check_{0};
  uint32_t last_connection_attempt_{0};
};

}  // namespace esphome::timebox_proxy

