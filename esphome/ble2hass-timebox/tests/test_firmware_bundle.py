from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[1]


class FirmwareBundleTest(unittest.TestCase):
    def test_required_files_exist(self):
        for relative_path in (
            "ble2hass.yaml",
            "secrets.example.yaml",
            "components/timebox_proxy/__init__.py",
            "components/timebox_proxy/timebox_proxy.h",
            "components/timebox_proxy/timebox_proxy.cpp",
        ):
            self.assertTrue((ROOT / relative_path).is_file(), relative_path)

    def test_esphome_2026_bluetooth_fix_is_present(self):
        init_py = (ROOT / "components/timebox_proxy/__init__.py").read_text()
        self.assertIn("request_bluetooth", init_py)
        self.assertIn("request_bluetooth()", init_py)
        self.assertIn('cg.add_library("BluetoothSerial", None)', init_py)
        self.assertIn('add_idf_sdkconfig_option("CONFIG_BT_CLASSIC_ENABLED", True)', init_py)
        self.assertIn('add_idf_sdkconfig_option("CONFIG_BT_SPP_ENABLED", True)', init_py)

    def test_component_uses_bluetooth_classic_spp(self):
        header = (ROOT / "components/timebox_proxy/timebox_proxy.h").read_text()
        source = (ROOT / "components/timebox_proxy/timebox_proxy.cpp").read_text()
        self.assertIn("#include <BluetoothSerial.h>", header)
        self.assertIn('bluetooth_.begin("ble2hass-timebox", true)', source)
        self.assertIn("BTAddress::fromEspBdAddr(this->address_, BTAddress::Type::Public)", source)
        self.assertIn("bluetooth_.connect(peer, this->rfcomm_channel_)", source)
        self.assertIn("bluetooth_.connected()", source)
        self.assertIn("ESP_SPP_ROLE_MASTER", source)
        self.assertIn('bluetooth_.begin("ble2hass-timebox", true, true)', source)

    def test_yaml_points_to_local_component(self):
        yaml = (ROOT / "ble2hass.yaml").read_text()
        self.assertIn("external_components:", yaml)
        self.assertIn("path: components", yaml)
        self.assertIn("components: [timebox_proxy]", yaml)
        self.assertIn("timebox_proxy:", yaml)

    def test_no_private_or_generated_files_are_in_bundle(self):
        forbidden_names = {"secrets.yaml", ".esphome"}
        forbidden_suffixes = (".bin", ".elf", ".map", ".appledouble")

        for path in ROOT.rglob("*"):
            relative = path.relative_to(ROOT)
            parts = set(relative.parts)
            self.assertTrue(forbidden_names.isdisjoint(parts), str(relative))
            self.assertFalse(path.name.startswith("._"), str(relative))
            self.assertFalse(path.name.endswith(forbidden_suffixes), str(relative))


if __name__ == "__main__":
    unittest.main()
