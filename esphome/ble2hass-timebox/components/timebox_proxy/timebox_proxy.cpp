#include "timebox_proxy.h"

#include <esp_arduino_version.h>
#include <cerrno>
#include <cstring>

#include "esphome/components/network/util.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::timebox_proxy {

static const char *const TAG = "timebox_proxy";
static constexpr size_t MAX_TCP_PACKET_SIZE = 8192;
static constexpr uint32_t CONNECTION_CHECK_INTERVAL_MS = 1000;
static constexpr uint32_t RECONNECT_INTERVAL_MS = 15000;

void TimeboxProxy::set_address(uint64_t address) {
  for (size_t i = 0; i < sizeof(this->address_); i++) {
    this->address_[i] = static_cast<uint8_t>((address >> (8 * (5 - i))) & 0xFF);
  }
}

void TimeboxProxy::setup() {
  this->tcp_packet_.reserve(512);

  // Arduino 4 selects initiator mode here. SDK config keeps BLE disabled.
#if ESP_ARDUINO_VERSION_MAJOR >= 4
  const auto started = this->bluetooth_.begin("ble2hass-timebox", true);
#else
  const auto started = this->bluetooth_.begin("ble2hass-timebox", true, true);
#endif
  if (!started) {
    ESP_LOGE(TAG, "Could not initialize Bluetooth Classic SPP");
    this->mark_failed();
    return;
  }
  this->bluetooth_.setTimeout(0);

  if (this->auto_reconnect_) {
    this->request_connect_();
  }
}

bool TimeboxProxy::setup_server_() {
  this->server_ = socket::socket_ip(SOCK_STREAM, 0);
  if (this->server_ == nullptr) {
    ESP_LOGE(TAG, "Could not create TCP server socket");
    return false;
  }

  int enable = 1;
  this->server_->setsockopt(SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
  if (this->server_->setblocking(false) != 0) {
    ESP_LOGE(TAG, "Could not make TCP server non-blocking: errno=%d", errno);
    return false;
  }

  struct sockaddr_storage server_address {};
  socklen_t address_length =
      socket::set_sockaddr_any(reinterpret_cast<sockaddr *>(&server_address), sizeof(server_address), this->tcp_port_);
  if (address_length == 0 ||
      this->server_->bind(reinterpret_cast<sockaddr *>(&server_address), address_length) != 0 ||
      this->server_->listen(1) != 0) {
    ESP_LOGE(TAG, "Could not bind TCP proxy on port %u: errno=%d", this->tcp_port_, errno);
    return false;
  }

  ESP_LOGI(TAG, "Divoom-compatible TCP proxy listening on port %u", this->tcp_port_);
  return true;
}

void TimeboxProxy::loop() {
  if (this->is_failed())
    return;

  // lwIP is initialized by the network component after DATA-priority setup.
  // Creating a socket before then asserts inside sys_mutex_lock on ESP-IDF.
  if (this->server_ == nullptr && network::is_connected() && !this->setup_server_()) {
    this->mark_failed();
    return;
  }

  this->accept_client_();
  this->read_client_();
  this->forward_bluetooth_input_();

  const uint32_t now = millis();
  if (now - this->last_connection_check_ >= CONNECTION_CHECK_INTERVAL_MS) {
    this->last_connection_check_ = now;
    const bool is_connected = this->bluetooth_.connected();
    this->connected_.store(is_connected);
    this->publish_connection_state_();
  }

  if (this->auto_reconnect_ && !this->connected_.load() && !this->connecting_.load() &&
      now - this->last_connection_attempt_ >= RECONNECT_INTERVAL_MS) {
    this->request_connect_();
  }
}

void TimeboxProxy::accept_client_() {
  if (this->server_ == nullptr)
    return;

  struct sockaddr_storage peer_address {};
  socklen_t peer_length = sizeof(peer_address);
  auto incoming = this->server_->accept(reinterpret_cast<sockaddr *>(&peer_address), &peer_length);
  if (incoming == nullptr)
    return;

  incoming->setblocking(false);
  int enable = 1;
  incoming->setsockopt(IPPROTO_TCP, TCP_NODELAY, &enable, sizeof(enable));

  this->close_client_();
  this->client_ = std::move(incoming);
  ESP_LOGI(TAG, "Home Assistant proxy client connected");
}

void TimeboxProxy::read_client_() {
  if (this->client_ == nullptr)
    return;

  uint8_t buffer[1024];
  while (true) {
    const ssize_t received = this->client_->read(buffer, sizeof(buffer));
    if (received > 0) {
      this->parse_tcp_bytes_(buffer, static_cast<size_t>(received));
      continue;
    }
    if (received == 0) {
      this->close_client_();
      return;
    }
    if (errno != EAGAIN && errno != EWOULDBLOCK) {
      ESP_LOGW(TAG, "TCP proxy read failed: errno=%d", errno);
      this->close_client_();
    }
    return;
  }
}

void TimeboxProxy::parse_tcp_bytes_(const uint8_t *data, size_t size) {
  for (size_t i = 0; i < size; i++) {
    const uint8_t byte = data[i];

    if (this->tcp_packet_.empty()) {
      if (byte == 0x69) {
        this->tcp_expected_length_ = 8;  // CONNECT + MAC + RFCOMM channel
      } else if (byte == 0x96) {
        this->tcp_expected_length_ = 7;  // DISCONNECT + MAC
      } else if (byte == 0x01) {
        this->tcp_expected_length_ = 0;  // Divoom frame, terminated by 0x02
      } else {
        continue;
      }
    }

    this->tcp_packet_.push_back(byte);

    if (this->tcp_packet_.size() > MAX_TCP_PACKET_SIZE) {
      ESP_LOGW(TAG, "Dropping oversized TCP proxy packet");
      this->tcp_packet_.clear();
      this->tcp_expected_length_ = 0;
      continue;
    }

    const bool fixed_packet_complete =
        this->tcp_expected_length_ > 0 && this->tcp_packet_.size() == this->tcp_expected_length_;
    const bool divoom_frame_complete =
        this->tcp_expected_length_ == 0 && this->tcp_packet_.front() == 0x01 && byte == 0x02;
    if (fixed_packet_complete || divoom_frame_complete) {
      this->handle_tcp_packet_();
      this->tcp_packet_.clear();
      this->tcp_expected_length_ = 0;
    }
  }
}

void TimeboxProxy::handle_tcp_packet_() {
  if (this->tcp_packet_.empty())
    return;

  if (this->tcp_packet_[0] == 0x69) {
    bool target_matches = this->tcp_packet_.size() == 8;
    for (size_t i = 0; target_matches && i < sizeof(this->address_); i++) {
      target_matches = this->tcp_packet_[i + 1] == this->address_[i];
    }
    target_matches = target_matches && this->tcp_packet_[7] == this->rfcomm_channel_;

    if (!target_matches) {
      ESP_LOGW(TAG, "Rejected proxy request for an unexpected device or RFCOMM channel");
      const uint8_t disconnected = 0x96;
      this->send_to_tcp_(&disconnected, 1);
      return;
    }
    if (!this->connected_.load())
      this->request_connect_();
    return;
  }

  if (this->tcp_packet_[0] == 0x96) {
    this->disconnect_();
    return;
  }

  if (this->tcp_packet_[0] == 0x01) {
    if (!this->connected_.load()) {
      const uint8_t marker = this->connecting_.load() ? 0x69 : 0x96;
      this->send_to_tcp_(&marker, 1);
      if (!this->connecting_.load())
        this->request_connect_();
      return;
    }

    const size_t written = this->bluetooth_.write(this->tcp_packet_.data(), this->tcp_packet_.size());
    if (written != this->tcp_packet_.size()) {
      ESP_LOGW(TAG, "Bluetooth transmit queue rejected a %u-byte packet", this->tcp_packet_.size());
      const uint8_t disconnected = 0x96;
      this->send_to_tcp_(&disconnected, 1);
    }
  }
}

void TimeboxProxy::forward_bluetooth_input_() {
  if (this->client_ == nullptr)
    return;

  uint8_t buffer[256];
  size_t length = 0;
  while (this->bluetooth_.available() > 0 && length < sizeof(buffer)) {
    const int value = this->bluetooth_.read();
    if (value < 0)
      break;
    buffer[length++] = static_cast<uint8_t>(value);
  }
  if (length > 0)
    this->send_to_tcp_(buffer, length);
}

void TimeboxProxy::send_to_tcp_(const uint8_t *data, size_t size) {
  if (this->client_ == nullptr || size == 0)
    return;

  size_t offset = 0;
  while (offset < size) {
    const ssize_t written = this->client_->write(data + offset, size - offset);
    if (written > 0) {
      offset += static_cast<size_t>(written);
      continue;
    }
    if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
      return;
    this->close_client_();
    return;
  }
}

void TimeboxProxy::close_client_() {
  if (this->client_ == nullptr)
    return;
  this->client_->shutdown(SHUT_RDWR);
  this->client_->close();
  this->client_.reset();
  this->tcp_packet_.clear();
  this->tcp_expected_length_ = 0;
}

void TimeboxProxy::request_connect_() {
  if (this->connected_.load() || this->connecting_.exchange(true))
    return;

  this->last_connection_attempt_ = millis();
  TaskHandle_t task_handle = nullptr;
  if (xTaskCreate(TimeboxProxy::connect_task_, "TimeboxConnect", 4096, this, 1, &task_handle) != pdPASS) {
    ESP_LOGE(TAG, "Could not create Timebox connection task");
    this->connecting_.store(false);
  }
}

void TimeboxProxy::connect_task_(void *parameter) {
  auto *proxy = static_cast<TimeboxProxy *>(parameter);
  proxy->perform_connect_();
  vTaskDelete(nullptr);
}

void TimeboxProxy::perform_connect_() {
  ESP_LOGI(TAG, "Connecting to Timebox Mini over Bluetooth Classic channel %u", this->rfcomm_channel_);
#if ESP_ARDUINO_VERSION_MAJOR >= 4
  // address_ is in ESP-IDF order. BTAddress stores the octets in reverse.
  const auto peer = BTAddress::fromEspBdAddr(this->address_, BTAddress::Type::Public);
  const bool connected = static_cast<bool>(this->bluetooth_.connect(peer, this->rfcomm_channel_));
#else
  const bool connected = this->bluetooth_.connect(
      this->address_, this->rfcomm_channel_, ESP_SPP_SEC_NONE, ESP_SPP_ROLE_MASTER);
#endif
  this->connected_.store(connected);
  this->connecting_.store(false);
  ESP_LOGI(TAG, "Timebox Mini Bluetooth connection %s", connected ? "established" : "failed");
}

void TimeboxProxy::disconnect_() {
  if (this->connected_.load() || this->connecting_.load())
    this->bluetooth_.disconnect();
  this->connected_.store(false);
  this->connecting_.store(false);
  this->publish_connection_state_();
}

void TimeboxProxy::publish_connection_state_() {
  const bool connected = this->connected_.load();
  if (this->connected_sensor_ != nullptr &&
      (!this->has_published_connection_ || connected != this->last_published_connected_)) {
    this->connected_sensor_->publish_state(connected);
  }
  this->last_published_connected_ = connected;
  this->has_published_connection_ = true;
}

void TimeboxProxy::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Timebox Mini Bluetooth Classic proxy:\n"
                "  Target: %02X:%02X:%02X:%02X:%02X:%02X\n"
                "  RFCOMM channel: %u\n"
                "  TCP port: %u\n"
                "  Auto reconnect: %s",
                this->address_[0], this->address_[1], this->address_[2], this->address_[3], this->address_[4],
                this->address_[5], this->rfcomm_channel_, this->tcp_port_, YESNO(this->auto_reconnect_));
}

}  // namespace esphome::timebox_proxy
