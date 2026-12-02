"""One version everywhere a release states it."""
import json
import re
from pathlib import Path

import wsiannotations as wa

ROOT = Path(__file__).resolve().parents[2]


def test_one_version_everywhere():
    cmake = re.search(r"project\(wsiannotations VERSION (\S+)", (ROOT / "CMakeLists.txt").read_text(encoding="utf-8"))
    pyproject = re.search(r'(?m)^version = "([^"]+)"', (ROOT / "pyproject.toml").read_text(encoding="utf-8"))
    npm = json.loads((ROOT / "js" / "package.json").read_text(encoding="utf-8"))["version"]
    changelog = re.search(r"(?m)^## (\S+)", (ROOT / "CHANGELOG.md").read_text(encoding="utf-8"))
    assert cmake and pyproject and changelog
    versions = {"CMakeLists.txt": cmake.group(1), "pyproject.toml": pyproject.group(1), "js/package.json": npm,
                "CHANGELOG.md (latest)": changelog.group(1), "the library": wa.__version__}
    assert len(set(versions.values())) == 1, versions
