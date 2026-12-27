"""Keep generated CMake projects out of the first-party inventory."""
from pathlib import Path
import tempfile
import unittest

from tools.audit_source import source_files


class SourceInventoryTests(unittest.TestCase):
    def test_ignore_only_out_of_source_builds(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for name in ("compiled", "in-source"):
                directory = root/name
                (directory/"CMakeFiles").mkdir(parents=True)
                (directory/"CMakeCache.txt").touch()
                (directory/"project.vcxproj").touch()
            (root/"in-source/CMakeLists.txt").touch()
            (root/"build").mkdir()
            (root/"build/script.py").touch()
            paths = {p.relative_to(root).as_posix() for p in source_files(root)}
            self.assertNotIn("compiled/project.vcxproj", paths)
            self.assertIn("in-source/project.vcxproj", paths)
            self.assertIn("build/script.py", paths)
