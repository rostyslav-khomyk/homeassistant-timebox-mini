import esphome.codegen as cg
from esphome.components import binary_sensor
from esphome.components.esp32 import add_idf_sdkconfig_option, request_bluetooth
import esphome.config_validation as cv
from esphome.const import (
    CONF_ID,
    CONF_MAC_ADDRESS,
    DEVICE_CLASS_CONNECTIVITY,
    ENTITY_CATEGORY_DIAGNOSTIC,
)


CONF_CONNECTED = "connected"
CONF_RFCOMM_CHANNEL = "rfcomm_channel"
CONF_TCP_PORT = "tcp_port"
CONF_AUTO_RECONNECT = "auto_reconnect"

AUTO_LOAD = ["socket"]
DEPENDENCIES = ["esp32", "network"]
MULTI_CONF = False

timebox_proxy_ns = cg.esphome_ns.namespace("timebox_proxy")
TimeboxProxy = timebox_proxy_ns.class_("TimeboxProxy", cg.Component)


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(TimeboxProxy),
            cv.Required(CONF_MAC_ADDRESS): cv.mac_address,
            cv.Optional(CONF_RFCOMM_CHANNEL, default=4): cv.int_range(min=1, max=30),
            cv.Optional(CONF_TCP_PORT, default=7777): cv.port,
            cv.Optional(CONF_AUTO_RECONNECT, default=True): cv.boolean,
            cv.Optional(CONF_CONNECTED): binary_sensor.binary_sensor_schema(
                device_class=DEVICE_CLASS_CONNECTIVITY,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_with_arduino,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cg.add(var.set_address(config[CONF_MAC_ADDRESS].as_hex))
    cg.add(var.set_rfcomm_channel(config[CONF_RFCOMM_CHANNEL]))
    cg.add(var.set_tcp_port(config[CONF_TCP_PORT]))
    cg.add(var.set_auto_reconnect(config[CONF_AUTO_RECONNECT]))

    if CONF_CONNECTED in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_CONNECTED])
        cg.add(var.set_connected_sensor(sens))

    # BluetoothSerial is bundled with Arduino-ESP32. Adding it here also tells
    # ESPHome's selective Arduino build to retain the library.
    cg.add_library("BluetoothSerial", None)
    request_bluetooth()

    # The original ESP32 supports Bluetooth Classic. SPP is the RFCOMM profile
    # used by the Timebox Mini; BLE remains disabled to save RAM.
    add_idf_sdkconfig_option("CONFIG_BT_ENABLED", True)
    add_idf_sdkconfig_option("CONFIG_BT_BLUEDROID_ENABLED", True)
    add_idf_sdkconfig_option("CONFIG_BT_CLASSIC_ENABLED", True)
    add_idf_sdkconfig_option("CONFIG_BT_SPP_ENABLED", True)
    add_idf_sdkconfig_option("CONFIG_BTDM_CTRL_MODE_BLE_ONLY", False)
    add_idf_sdkconfig_option("CONFIG_BTDM_CTRL_MODE_BTDM", False)
    add_idf_sdkconfig_option("CONFIG_BTDM_CTRL_MODE_BR_EDR_ONLY", True)
    add_idf_sdkconfig_option("CONFIG_BT_BLE_ENABLED", False)
