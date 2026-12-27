"""Check the host's source boundaries without any device, SDK or compiler."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SENSORS = ROOT / "sensors"
MODULES = SENSORS / "modules"
SHARED = SENSORS / "shared"
INCLUDES = re.compile(r'^\s*#\s*include\s*["<]([^">]+)[">]', re.MULTILINE)


def dependencies(roots):
    """Walk direct and transitive includes, keeping SDK include names as leaves."""
    todo = list(roots)
    seen = set()
    names = set()
    while todo:
        source = todo.pop().resolve()
        if source in seen:
            continue
        seen.add(source)
        names.add(source.name)
        for include in INCLUDES.findall(source.read_text(encoding="utf-8-sig")):
            local = source.parent / include
            if not local.is_file():
                local = ROOT / include
            if local.is_file():
                todo.append(local)
            else:
                names.add(Path(include).name)
    return names


class WorkspaceDependencies(unittest.TestCase):
    def test_application_and_window_only_use_module_interfaces(self):
        names = dependencies([ROOT / "main.cpp", ROOT / "SensorMainWindow.cpp", ROOT / "AppSettings.cpp",
                              MODULES / "WorkspaceModule.cpp"])
        self.assertTrue({"DepthCameraModule.h", "TactileGloveModule.h", "MagneticTactileModule.h"} <= names)
        self.assertFalse(names & {"DepthSdk.h", "CxwlGlove.h", "CxwlTactile.h", "QSerialPort", "QSerialPortInfo",
                                  "DepthSdkClient.h", "RvSessionController.h", "MotionWindow.h",
                                  "TactileGloveWidget.h", "TactileVisualizationWidget.h", "TactileDockWidget.h"})

    def test_camera_does_not_require_touch_hardware(self):
        sources = [*MODULES.glob("DepthCamera*.cpp"), *SENSORS.joinpath("motion").glob("*.cpp")]
        sources += [p for p in SENSORS.glob("*.cpp") if not p.name.startswith("Tactile")]
        names = dependencies(sources)
        self.assertIn("DepthSdk.h", names)
        self.assertIn("ContactTimeline.h", names)
        self.assertFalse(names & {"CxwlGlove.h", "CxwlTactile.h", "QSerialPort", "QSerialPortInfo"})
        self.assertFalse([name for name in names if name.startswith("Tactile")])

    def test_glove_does_not_require_magnetic_frames_or_camera(self):
        names = dependencies([MODULES / "TactileGloveModule.cpp", MODULES / "GloveContact.cpp",
                              *SENSORS.glob("TactileGlove*.cpp")])
        self.assertIn("CxwlGlove.h", names)
        self.assertNotIn("QSerialPort", names)
        self.assertIn("TactileForce.h", names)
        self.assertFalse(names & {"DepthSdk.h", "RvSessionController.h", "QSerialPort", "QSerialPortInfo",
                                  "TactileFrame.h", "TactileHistory.h", "TactileVisualizationWidget.h",
                                  "TactileSerialSource.h", "TactileDockWidget.h"})

    def test_magnetic_does_not_require_glove_or_camera(self):
        sources = [MODULES / "MagneticTactileModule.cpp", ROOT / "TactileDockWidget.cpp"]
        sources += [p for p in SENSORS.glob("Tactile*.cpp") if not p.name.startswith("TactileGlove")]
        names = dependencies(sources)
        self.assertIn("CxwlTactile.h", names)
        self.assertNotIn("QSerialPort", names)
        self.assertFalse(names & {"CxwlGlove.h", "DepthSdk.h", "RvSessionController.h"})
        self.assertFalse([name for name in names if name.startswith("TactileGlove")])

    def test_shared_does_not_import_an_acquisition_module(self):
        names = dependencies([MODULES / "WorkspaceModule.h", *SHARED.glob("*.h"), *SHARED.glob("*.cpp")])
        self.assertFalse(names & {"CxwlGlove.h", "DepthSdk.h", "QSerialPort", "QSerialPortInfo",
                                  "TactileFrame.h", "TactileHistory.h", "TactileSerialSource.h",
                                  "TactileGloveWidget.h", "RvSessionController.h", "SensorMainWindow.h"})


if __name__ == "__main__":
    unittest.main()
